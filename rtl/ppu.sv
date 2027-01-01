// 後處理單元（docs/npu-spec.md 第 5 節）：N 條通道，一個週期對 N 個通道各看窗口裡的一個位置。
//
//   for 每個輸出位置 (oy, ox)：for 每 N 個通道：for 窗口裡的每一格 (fy, fx)：一個週期
//                                                平均：再停 DIV_CYCLES 個週期做除法
//
// 最大、平均共用同一條路：每一格都同時更新「目前最大」與「目前總和」。最大的答案在最後一格當場寫出去；
// 平均要除，一個週期只算商的一個位元，所以最後一格之後停下來算，算完的那個週期寫。
// ReLU 就是 1×1 的最大池化，下限設成 zero point，不需要另外的硬體。
module ppu #(
    parameter  int unsigned N     = npu_pkg::ARRAY_N,
    localparam int unsigned A_W   = npu_pkg::BUF_AW,
    localparam int unsigned D_W   = npu_pkg::DIM_W,
    localparam int unsigned K_W   = npu_pkg::K_W,
    localparam int unsigned M_W   = npu_pkg::M_W,
    localparam int unsigned CO_W  = npu_pkg::COORD_W,
    localparam int unsigned CNT_W = npu_pkg::BUF_AW + 1,       // 窗口裡最多 8192 個圖裡的點（IBUF 就這麼大）
    localparam int unsigned SUM_W = CNT_W + npu_pkg::INT8_W    // 8192 × (−128) = −2^20，留有餘裕
) (
    input  logic clk,
    input  logic rst_n,
    input  logic start,  // ready = 1 時看到 1，下一個週期是週期 0
    output logic ready,
    output logic done,   // 最後一個週期

    input logic                   average,     // 0：最大（含 ReLU）；1：平均
    input logic        [ D_W-1:0] filter_h,
    input logic        [ D_W-1:0] in_h,
    input logic        [ D_W-1:0] in_w,
    input logic        [ D_W-1:0] out_h,
    input logic        [ D_W-1:0] out_w,
    input logic        [ K_W-1:0] filter_w,
    input logic        [ K_W-1:0] stride_h,
    input logic        [ K_W-1:0] stride_w,
    input logic signed [CO_W-1:0] first_iy,
    input logic signed [CO_W-1:0] first_ix,
    input logic        [ A_W-1:0] first_org,
    input logic        [ A_W-1:0] pixel_step,
    input logic        [ A_W-1:0] row_step,
    input logic        [ A_W-1:0] org_dx,
    input logic        [ A_W-1:0] org_dy,
    input logic        [ M_W-1:0] channels,
    input logic signed [     7:0] act_min,
    input logic signed [     7:0] act_max,

    output logic [A_W-1:0] ibuf_addr[N],
    input  logic [    7:0] ibuf_data[N],
    output logic           obuf_we[N],
    output logic [A_W-1:0] obuf_addr,
    output logic [    7:0] obuf_data[N]
);
  // ---- 四層迴圈的計數器，最裡面的先走 ----
  logic busy;
  logic [D_W-1:0] fy, ox, oy;
  logic [K_W-1:0] fx;
  logic [M_W-1:0] c0;  // 這一組的第一個通道
  logic last_fx, last_cell, last_group, last_ox, last_oy;
  assign last_fx    = fx == filter_w - 1'b1;
  assign last_cell  = last_fx && fy == filter_h - 1'b1;
  assign last_group = (M_W + 1)'(c0) + (M_W + 1)'(N) >= (M_W + 1)'(channels);
  assign last_ox    = ox == out_w - 1'b1;
  assign last_oy    = oy == out_h - 1'b1;

  // ---- 除法：窗口走完之後停幾個週期，迴圈的計數器不動 ----
  logic dividing, last_step, window_end;
  logic [$clog2(npu_pkg::DIV_CYCLES)-1:0] div_step;
  assign last_step = 32'(div_step) == npu_pkg::DIV_CYCLES - 1;
  always_ff @(posedge clk) begin
    if (!rst_n) dividing <= 1'b0;
    else if (dividing) dividing <= !last_step;
    else dividing <= busy && average && last_cell;
    div_step <= dividing ? div_step + 1'b1 : '0;
  end
  // 這 N 個通道做完了：答案在這個週期寫出去，下一個週期換下一組。
  assign window_end = average ? dividing && last_step : busy && last_cell;
  assign done       = window_end && last_group && last_ox && last_oy;
  assign ready      = !busy;

  logic signed [CO_W-1:0] iy0, ix0;          // 窗口左上角的座標
  logic [A_W-1:0] org, row_org, off, row_off;  // 位址＝窗口左上角＋窗口裡的位移（第 24 章）

  always_ff @(posedge clk) begin
    if (!rst_n || ready || done) begin  // 閒著，或剛做完：全部回到起點
      busy <= rst_n && ready && start;
      {fy, fx, c0, ox, oy} <= '0;
      {off, row_off} <= '0;
      iy0     <= first_iy;
      ix0     <= first_ix;
      org     <= first_org;
      row_org <= first_org;
      obuf_addr <= '0;
    end else if (!last_fx) begin  // 右邊一格
      fx  <= fx + 1'b1;
      off <= off + pixel_step;
    end else if (!last_cell) begin  // 窗口的下一列
      fx      <= '0;
      fy      <= fy + 1'b1;
      row_off <= row_off + row_step;
      off     <= row_off + row_step;
    end else if (window_end) begin  // 窗口走完（平均的話，除法也做完了）：換下一組
      {fy, fx} <= '0;
      {off, row_off} <= '0;
      if (!last_group) begin
        c0        <= c0 + M_W'(N);
        obuf_addr <= obuf_addr + A_W'(N);
      end else begin  // 下一個輸出位置
        c0        <= '0;
        obuf_addr <= obuf_addr - A_W'(c0) + A_W'(channels);
        if (!last_ox) begin
          ox  <= ox + 1'b1;
          ix0 <= ix0 + $signed({1'b0, stride_w});
          org <= org + org_dx;
        end else begin
          ox      <= '0;
          oy      <= oy + 1'b1;
          ix0     <= first_ix;
          iy0     <= iy0 + $signed({1'b0, stride_h});
          row_org <= row_org + org_dy;
          org     <= row_org + org_dy;
        end
      end
    end
  end

  // ---- 這一格在圖裡嗎 ----
  logic signed [CO_W-1:0] iy, ix;
  logic in_image, first_cell;
  assign iy = iy0 + $signed(CO_W'(fy));
  assign ix = ix0 + $signed(CO_W'(fx));
  assign in_image = !iy[CO_W-1] && !ix[CO_W-1] && iy < $signed(CO_W'(in_h)) && ix < $signed(CO_W'(in_w));
  assign first_cell = fy == 0 && fx == 0;

  // 圖裡的點有幾個：N 條通道看的是同一格，共用一個計數器。
  logic [CNT_W-1:0] count_q, count;
  assign count = (first_cell ? '0 : count_q) + CNT_W'(in_image);
  always_ff @(posedge clk) if (!dividing) count_q <= count;

  // ---- N 條通道 ----
  for (genvar c = 0; c < N; c++) begin : g_lane
    logic signed [7:0] x, best_q, best;
    logic signed [SUM_W-1:0] sum_q, sum;
    assign ibuf_addr[c] = org + off + A_W'(c0) + A_W'(c);
    assign x = ibuf_data[c];
    always_comb begin
      best = first_cell ? 8'sh80 : best_q;  // 從 −128 開始
      sum  = first_cell ? '0 : sum_q;
      if (in_image) begin
        if (x > best) best = x;
        sum = sum + SUM_W'(x);
      end
    end
    always_ff @(posedge clk) begin
      if (!dividing) begin  // 除法做完之前，總和要留著
        best_q <= best;
        sum_q  <= sum;
      end
    end

    logic signed [8:0] quotient, value;
    avg_div #(.CNT_W(CNT_W)) u_div (.clk, .step(div_step), .sum(sum_q), .count(count_q), .quotient);
    assign value = average ? quotient : 9'(best);
    logic signed [7:0] clamped;
    always_comb begin
      if (value < 9'(act_min)) clamped = act_min;
      else if (value > 9'(act_max)) clamped = act_max;
      else clamped = value[7:0];
    end
    assign obuf_data[c] = clamped;
    assign obuf_we[c] = window_end && (M_W + 1)'(c0) + (M_W + 1)'(c) < (M_W + 1)'(channels);
  end
endmodule
