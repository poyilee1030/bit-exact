// 一層的計算（conv2d、depthwise、全連接）：輸入與權重已經在 IBUF、WBUF 裡，算完放在 OBUF（docs/npu-spec.md 第 3、4 節）。
//
//   IBUF ─▶ 減 zero point（圖外送 0）─┐
//    ▲                               ├─▶ gemm ─▶ OBUF
//    └── addr_gen ◀── 第幾列、第幾個 ──┤
//   WBUF ─▶ 權重、每個通道的 m、s、bias ┘
//
// conv2d、全連接是一次矩陣乘法；depthwise 每個輸入通道一次，一次接一次、中間不空週期。
// 整層要放得進緩衝區（只有一塊）；放不進的由外面擋下，這裡不檢查。
module npu_compute #(
    parameter  int unsigned N     = npu_pkg::ARRAY_N,
    localparam int unsigned A_W   = npu_pkg::BUF_AW,
    localparam int unsigned D_W   = npu_pkg::DIM_W,
    localparam int unsigned K_W   = npu_pkg::K_W,
    localparam int unsigned M_W   = npu_pkg::M_W,
    localparam int unsigned P_W   = npu_pkg::P_W,
    localparam int unsigned CO_W  = npu_pkg::COORD_W,
    localparam int unsigned ROW_W = $clog2(N)
) (
    input  logic clk,
    input  logic rst_n,
    input  logic start,     // ready = 1 時看到 1，下一個週期就是這一層計算的週期 0
    output logic ready,
    output logic done,      // 最後一個週期
    output logic overflow,  // 這一層到目前為止有累加值超出 int32；start 時清掉

    // 層的設定（include/bitexact/npu/layer_config.h 換算）；忙的時候不能變
    input logic        [ P_W-1:0] dim_p,        // OH × OW
    input logic        [ K_W-1:0] dim_k,
    input logic        [ M_W-1:0] dim_m,
    input logic        [ M_W-1:0] groups,       // 幾次矩陣乘法：depthwise 是 C_in，其他是 1
    input logic        [ D_W-1:0] in_h,
    input logic        [ D_W-1:0] in_w,
    input logic        [ D_W-1:0] out_w,
    input logic        [ K_W-1:0] filter_w,
    input logic        [ K_W-1:0] filter_c,
    input logic        [ K_W-1:0] stride_h,
    input logic        [ K_W-1:0] stride_w,
    input logic signed [CO_W-1:0] first_iy,
    input logic signed [CO_W-1:0] first_ix,
    input logic        [ A_W-1:0] first_org,
    input logic        [ A_W-1:0] pixel_step,
    input logic        [ A_W-1:0] row_step,
    input logic        [ A_W-1:0] org_dx,
    input logic        [ A_W-1:0] org_dy,
    input logic        [ A_W-1:0] weights_at,   // 權重在 WBUF 的哪裡開始（前面是每個通道 12 位元組的 m、s、bias）
    input logic        [ A_W-1:0] weight_dk,    // k 加 1，權重的位址加多少
    input logic        [ A_W-1:0] weight_dm,    // m 加 1，權重的位址加多少
    input logic        [ A_W-1:0] out_channels, // OBUF 裡相鄰兩個輸出位置差幾個位元組 = C_out
    input logic signed [     7:0] in_zp,
    input logic signed [     7:0] out_zp,
    input logic signed [     7:0] act_min,
    input logic signed [     7:0] act_max,

    // 三塊緩衝區的埠。ibuf_data 已經存過一次（RD_STAGES 個週期之後）；wbuf 的兩個是 SRAM 直接出來的（1 個週期之後），要馬上存
    output logic        [A_W-1:0] ibuf_addr[N],
    input  logic        [    7:0] ibuf_data[N],
    output logic                  weight_en,
    output logic        [A_W-1:0] weight_addr,      // N 個相鄰的權重
    input  logic        [    7:0] weight_data[N],
    output logic                  param_en,
    output logic        [A_W-1:0] param_addr,       // 一個通道的 m、s、bias，12 個相鄰的位元組
    input  logic        [    7:0] param_data[12],
    output logic                  obuf_we[N],
    output logic        [A_W-1:0] obuf_addr,
    output logic        [    7:0] obuf_data[N],
    output logic                             acc_valid[N],  // 給測試看：這個週期送進再量化的累加值
    output logic        [           A_W-1:0] acc_addr,      // 它的 int8 會寫到 OBUF 的哪裡（第 0 個；之後的依序加 1）
    output logic signed [npu_pkg::ACC_W-1:0] acc[N]
);
  // ---- 矩陣乘法引擎（第 23 章） ----
  logic gemm_start, gemm_ready, gemm_done, gemm_over;
  logic loading, lead, requant;
  logic [P_W-1:0] cnt;
  logic [K_W-1:0] k_base;
  logic [M_W-1:0] m_base;
  logic load_column;
  logic signed [npu_pkg::INT8_W-1:0] weight[N];
  logic signed [npu_pkg::XOFF_W-1:0] x[N];
  logic signed [31:0] bias[N], mult[N];
  logic signed [5:0] shift[N];
  logic signed [npu_pkg::INT8_W-1:0] out_data[N];
  /* verilator lint_off PINCONNECTEMPTY */
  gemm #(.N(N)) u_gemm (
      .clk, .rst_n, .start(gemm_start), .dim_p, .dim_k, .dim_m, .load_column, .ready(gemm_ready), .done(gemm_done),
      .loading, .streaming(), .lead, .requant, .cnt, .k_base, .m_base,
      .weight, .x, .bias, .mult, .shift, .zp(out_zp), .act_min, .act_max,
      .acc_valid, .out_acc(acc), .out_valid(obuf_we), .out_data, .overflow(gemm_over)
  );
  /* verilator lint_on PINCONNECTEMPTY */

  // ---- 第幾次矩陣乘法（depthwise 的輸入通道） ----
  logic [M_W-1:0] group;      // 0 … groups − 1；同時是 IBUF 裡輸入通道的位移
  logic [M_W-1:0] group_out;  // 這一次的第 0 個輸出通道 = group × M
  logic last_group, over_q;
  logic [npu_pkg::RD_STAGES-1:0] done_q;  // gemm 說做完的是「前面」；最後一個 int8 晚 RD_STAGES 個週期才寫出去
  assign last_group = group == groups - 1'b1;
  always_ff @(posedge clk) done_q <= rst_n ? {done_q[npu_pkg::RD_STAGES-2:0], gemm_done && last_group} : '0;
  assign done       = done_q[npu_pkg::RD_STAGES-1];
  assign ready      = gemm_ready && !gemm_done && done_q == '0;
  assign gemm_start = (ready && start) || (gemm_done && !last_group);
  assign overflow   = over_q || gemm_over;
  always_ff @(posedge clk) begin
    if (!rst_n || (ready && start)) begin
      group     <= '0;
      group_out <= '0;
      over_q    <= 1'b0;
    end else begin
      over_q <= overflow;
      if (gemm_done && !last_group) begin
        group     <= group + 1'b1;
        group_out <= group_out + dim_m;
      end
    end
  end

  // ---- 輸入：位址產生，減 zero point ----
  logic k_rewind;
  assign k_rewind = requant || gemm_ready;  // 每一塊 M 都從 k = 0 重新走
  logic in_image[N];
  addr_gen #(.N(N)) u_addr (
      .clk, .rst_n, .rewind(k_rewind), .loading, .lane(cnt[ROW_W-1:0]), .lead,
      .in_h, .in_w, .out_w, .filter_w, .filter_c, .stride_h, .stride_w, .first_iy, .first_ix,
      .first_org(first_org + A_W'(group)), .pixel_step, .row_step, .org_dx, .org_dy, .addr(ibuf_addr), .in_image
  );
  // 「在不在圖裡」跟著位址一起走：值回來的時候，它也剛好到。
  logic in_image_q[npu_pkg::RD_STAGES][N];
  always_ff @(posedge clk) begin
    in_image_q[0] <= in_image;
    for (int i = 1; i < npu_pkg::RD_STAGES; i++) in_image_q[i] <= in_image_q[i-1];
  end
  for (genvar r = 0; r < N; r++) begin : g_x
    assign x[r] = in_image_q[npu_pkg::RD_STAGES-1][r] ? npu_pkg::XOFF_W'($signed(ibuf_data[r])) - npu_pkg::XOFF_W'(in_zp) : '0;
  end

  // ---- 權重：W[k][m] 在 weights_at + k × weight_dk + (group_out + m) × weight_dm ----
  // 一個週期只拿得到相鄰的 N 個。哪 N 個相鄰？看檔案怎麼排：
  //   conv2d、全連接：同一個輸出通道的權重排在一起（weight_dk = 1）→ 一個週期拿 N 個 k，載入陣列的一行。
  //   depthwise：同一個 k 的全部通道排在一起（weight_dm = 1）→ 一個週期拿 N 個 m，載入陣列的一列。
  // 兩種都是 N 個週期載完一塊。group_out 直接加就對：depthwise 的 weight_dm 是 1；其他只有一組，group_out 是 0。
  logic [A_W-1:0] weight_k, weight_m, weight_i;  // k_base 的部分、m_base 的部分、這一塊裡的第幾個週期
  logic last_load;
  assign load_column = weight_dk == 1;
  assign last_load   = loading && cnt == P_W'(N - 1);
  always_ff @(posedge clk) begin
    if (!rst_n || last_load || gemm_ready) weight_i <= '0;
    else if (loading) weight_i <= weight_i + (load_column ? weight_dm : weight_dk);
    if (!rst_n || k_rewind) weight_k <= '0;
    else if (last_load) weight_k <= weight_k + A_W'(N) * weight_dk;  // 乘以常數 N：移位就好
    if (!rst_n || gemm_ready) weight_m <= '0;
    else if (requant && cnt == dim_p - 1'b1) weight_m <= weight_m + A_W'(N) * weight_dm;
  end
  assign weight_en   = loading;
  assign weight_addr = weights_at + weight_k + weight_m + weight_i + A_W'(group_out);
  always_ff @(posedge clk) for (int i = 0; i < N; i++) weight[i] <= weight_data[i];

  // ---- 每個通道的 m、s、bias：這一塊 M 的第一次載入時，一個週期讀一個通道（12 位元組）進暫存器 ----
  // 走 WBUF 的另一個埠，所以和讀權重同時進行。位址是 12 的倍數，也就是 4 的倍數：12 個位元組一列就放得下或剛好跨一次。
  logic param_q;
  logic [ROW_W-1:0] param_ch;
  assign param_en   = loading && k_base == 0;
  assign param_addr = A_W'(12) * (A_W'(group_out) + A_W'(m_base) + A_W'(cnt));  // × 12 = × 8 ＋ × 4
  logic [31:0] word[3];
  for (genvar b = 0; b < 12; b++) begin : g_p
    assign word[b/4][8*(b%4)+:8] = param_data[b];  // 小端序，和檔案、RISC-V 一樣
  end
  always_ff @(posedge clk) begin
    param_q  <= param_en;
    param_ch <= cnt[ROW_W-1:0];
    if (param_q) begin
      mult[param_ch]  <= word[0];
      shift[param_ch] <= word[1][5:0];
      bias[param_ch]  <= word[2];
    end
  end

  // ---- 輸出：第 cnt 個位置、第 group_out + m_base 個通道起的 N 個 ----
  logic [A_W-1:0] out_row;  // cnt × C_out
  always_ff @(posedge clk) begin
    if (!requant) out_row <= '0;
    else out_row <= out_row + out_channels;
  end
  // 位址跟著值走：讀累加器的位址還要再等 RD_STAGES 個週期才給（後面的時間），再 RD_STAGES 個週期值才出來，
  // 再走過 RQ_STAGES 排正反器才變成 int8。位址也走一樣多排。
  localparam int unsigned ACC_LAG = 2 * npu_pkg::RD_STAGES;
  logic [A_W-1:0] addr_q[ACC_LAG+npu_pkg::RQ_STAGES];
  always_ff @(posedge clk) begin
    addr_q[0] <= out_row + A_W'(group_out) + A_W'(m_base);
    for (int i = 1; i < $size(addr_q); i++) addr_q[i] <= addr_q[i-1];
  end
  assign acc_addr  = addr_q[ACC_LAG-1];
  assign obuf_addr = addr_q[$size(addr_q)-1];
  for (genvar c = 0; c < N; c++) begin : g_out
    assign obuf_data[c] = out_data[c];  // 緩衝區只管位元組，不管有沒有號
  end
endmodule
