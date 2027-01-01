// 位址產生（docs/npu-spec.md 第 3 節）：第 p 個輸出位置的第 k 個輸入，在 IBUF 的哪裡、是不是圖外。
//
// 定義是 iy = oy × stride − pad + fy、位址 = (iy × W + ix) × C + ic。照抄的話每個週期要 N 組乘法；
// 但是 p 和 k 都是一個一個往下走的，所以只要在「上一個」加上固定的步長，全部用加法器就夠：
//
//   位址 = org（這個窗口的左上角，跟著 p 走） + off（窗口裡的第 k 個，跟著 k 走）
//
// k 在「載入權重」的 N 個週期裡走：那 N 個週期剛好一個週期一個 k，走到哪就把 (fy, fx, off) 記在第 i 列。
// p 在「流過」的時候走：一個週期一個窗口，N 列各自加上自己記住的那一份。
//
// 位址只留 A_W 個位元。中間的值可能是負的（窗口的左上角在圖外）或繞過頭，沒有關係：加法繞一圈還是對的，
// 而真正會用到的點都在圖裡，最後一定落在 [0, 緩衝區大小)。
module addr_gen #(
    parameter  int unsigned N    = npu_pkg::ARRAY_N,
    localparam int unsigned A_W  = npu_pkg::BUF_AW,
    localparam int unsigned D_W  = npu_pkg::DIM_W,
    localparam int unsigned K_W  = npu_pkg::K_W,
    localparam int unsigned CO_W = npu_pkg::COORD_W,
    localparam int unsigned ROW_W = $clog2(N)
) (
    input logic             clk,
    input logic             rst_n,
    input logic             rewind,     // k 回到 0（下一塊 M 或下一次矩陣乘法之前）
    input logic             loading,    // k 往前走一步，走之前的值記在第 lane 列
    input logic [ROW_W-1:0] lane,
    input logic             lead,       // p 往前走一步：第 0 列這個週期讀這個窗口，其他列下一個週期才讀

    // 形狀（C++ 端由層的形狀換算好，include/bitexact/npu/layer_config.h）；忙的時候不能變
    input logic        [ D_W-1:0] in_h,
    input logic        [ D_W-1:0] in_w,
    input logic        [ D_W-1:0] out_w,
    input logic        [ K_W-1:0] filter_w,
    input logic        [ K_W-1:0] filter_c,   // 窗口的一格要走幾個 k：conv2d 是 C_in，depthwise 是 1，全連接是 K
    input logic        [ K_W-1:0] stride_h,
    input logic        [ K_W-1:0] stride_w,
    input logic signed [CO_W-1:0] first_iy,   // 第 0 個窗口左上角的座標：−pad_top、−pad_left
    input logic signed [CO_W-1:0] first_ix,
    input logic        [ A_W-1:0] first_org,  // 它的位址（含 depthwise 的輸入通道）
    input logic        [ A_W-1:0] pixel_step, // 往右一格差幾個位元組 = C
    input logic        [ A_W-1:0] row_step,   // 往下一格 = W × C
    input logic        [ A_W-1:0] org_dx,     // 窗口往右一步 = stride_w × C
    input logic        [ A_W-1:0] org_dy,     // 窗口往下一步 = stride_h × W × C

    output logic [A_W-1:0] addr[N],
    output logic           in_image[N]          // 0 = 圖外（padding）：送 0，不讀記憶體
);
  // ---- k：窗口裡的第幾個 ----
  logic [K_W-1:0] fy, fx, fc;             // fc 從 0 走到 filter_c − 1，再換下一格
  logic [A_W-1:0] off, pixel_off, row_off;  // 目前的 k、這一格的開頭、這一列的開頭
  logic [K_W-1:0] lane_fy[N], lane_fx[N];
  logic [A_W-1:0] lane_off[N];

  always_ff @(posedge clk) begin
    if (!rst_n || rewind) begin
      {fy, fx, fc} <= '0;
      {off, pixel_off, row_off} <= '0;
    end else if (loading) begin
      lane_fy[lane]  <= fy;
      lane_fx[lane]  <= fx;
      lane_off[lane] <= off;
      if (fc != filter_c - 1'b1) begin  // 同一格的下一個通道
        fc  <= fc + 1'b1;
        off <= off + 1'b1;
      end else if (fx != filter_w - 1'b1) begin  // 右邊一格
        fc        <= '0;
        fx        <= fx + 1'b1;
        pixel_off <= pixel_off + pixel_step;
        off       <= pixel_off + pixel_step;
      end else begin  // 下一列的最左邊
        fc        <= '0;
        fx        <= '0;
        fy        <= fy + 1'b1;
        row_off   <= row_off + row_step;
        pixel_off <= row_off + row_step;
        off       <= row_off + row_step;
      end
    end
  end

  // ---- p：第幾個窗口 ----
  logic        [ D_W-1:0] ox;
  logic signed [CO_W-1:0] iy0, ix0;       // 窗口左上角在輸入圖上的座標
  logic        [ A_W-1:0] org, row_org;   // 它的位址、這一列第一個窗口的位址

  always_ff @(posedge clk) begin
    if (!rst_n || loading && !lead) begin  // 每一塊 K 都要把 P 個窗口從頭走一次
      ox      <= '0;
      iy0     <= first_iy;
      ix0     <= first_ix;
      org     <= first_org;
      row_org <= first_org;
    end else if (lead) begin
      if (ox != out_w - 1'b1) begin
        ox  <= ox + 1'b1;
        ix0 <= ix0 + $signed({1'b0, stride_w});
        org <= org + org_dx;
      end else begin
        ox      <= '0;
        iy0     <= iy0 + $signed({1'b0, stride_h});
        ix0     <= first_ix;
        row_org <= row_org + org_dy;
        org     <= row_org + org_dy;
      end
    end
  end

  // 第 1 列以後看到的是上一個週期的窗口。
  logic signed [CO_W-1:0] iy0_q, ix0_q;
  logic        [ A_W-1:0] org_q;
  always_ff @(posedge clk) begin
    iy0_q <= iy0;
    ix0_q <= ix0;
    org_q <= org;
  end

  // ---- 兩者相加，N 列各一份 ----
  for (genvar r = 0; r < N; r++) begin : g_lane
    logic signed [CO_W-1:0] iy, ix;
    assign iy = (r == 0 ? iy0 : iy0_q) + $signed({1'b0, lane_fy[r]});
    assign ix = (r == 0 ? ix0 : ix0_q) + $signed({1'b0, lane_fx[r]});
    // 座標是有號數：負的就是圖的上面或左邊。先看符號，再和（一定是正的）高、寬比。
    assign in_image[r] = !iy[CO_W-1] && !ix[CO_W-1] && iy < $signed(CO_W'(in_h)) && ix < $signed(CO_W'(in_w));
    assign addr[r] = (r == 0 ? org : org_q) + lane_off[r];
  end
endmodule
