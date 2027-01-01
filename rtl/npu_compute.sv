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

    // 三塊緩衝區的埠
    output logic        [A_W-1:0] ibuf_addr[N],
    input  logic        [    7:0] ibuf_data[N],
    output logic        [A_W-1:0] wbuf_addr[N+12],  // 前 N 個讀權重，後 12 個讀一個通道的 m、s、bias
    input  logic        [    7:0] wbuf_data[N+12],
    output logic                  obuf_we[N],
    output logic        [A_W-1:0] obuf_addr,
    output logic        [    7:0] obuf_data[N],
    output logic                             acc_valid[N],  // 給測試看：這個週期讀出來、送進再量化的累加值
    output logic        [           A_W-1:0] acc_addr,      // 它的 int8 會寫到 OBUF 的哪裡（第 0 個；之後的依序加 1）
    output logic signed [npu_pkg::ACC_W-1:0] acc[N]
);
  // ---- 矩陣乘法引擎（第 23 章） ----
  logic gemm_start, gemm_ready, gemm_done, gemm_over;
  logic loading, lead, requant;
  logic [P_W-1:0] cnt;
  logic [K_W-1:0] k_base;
  logic [M_W-1:0] m_base;
  logic signed [npu_pkg::INT8_W-1:0] weight[N];
  logic signed [npu_pkg::XOFF_W-1:0] x[N];
  logic signed [31:0] bias[N], mult[N];
  logic signed [5:0] shift[N];
  logic signed [npu_pkg::INT8_W-1:0] out_data[N];
  /* verilator lint_off PINCONNECTEMPTY */
  gemm #(.N(N)) u_gemm (
      .clk, .rst_n, .start(gemm_start), .dim_p, .dim_k, .dim_m, .ready(gemm_ready), .done(gemm_done),
      .loading, .streaming(), .lead, .requant, .cnt, .k_base, .m_base,
      .weight, .x, .bias, .mult, .shift, .zp(out_zp), .act_min, .act_max,
      .acc_valid, .out_acc(acc), .out_valid(obuf_we), .out_data, .overflow(gemm_over)
  );
  /* verilator lint_on PINCONNECTEMPTY */

  // ---- 第幾次矩陣乘法（depthwise 的輸入通道） ----
  logic [M_W-1:0] group;      // 0 … groups − 1；同時是 IBUF 裡輸入通道的位移
  logic [M_W-1:0] group_out;  // 這一次的第 0 個輸出通道 = group × M
  logic last_group, over_q;
  assign last_group = group == groups - 1'b1;
  assign done       = gemm_done && last_group;
  assign ready      = gemm_ready && (!gemm_done || last_group);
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
  for (genvar r = 0; r < N; r++) begin : g_x
    assign x[r] = in_image[r] ? npu_pkg::XOFF_W'($signed(ibuf_data[r])) - npu_pkg::XOFF_W'(in_zp) : '0;
  end

  // ---- 權重：weights_at + k × weight_dk + (group_out + m) × weight_dm ----
  // depthwise 的 weight_dm 是 1、全部通道排在一起；conv2d 只有一組，group_out 永遠是 0。所以 group_out 直接加就對。
  logic [A_W-1:0] weight_k, weight_m;
  always_ff @(posedge clk) begin
    if (!rst_n || k_rewind) weight_k <= '0;
    else if (loading) weight_k <= weight_k + weight_dk;
    if (!rst_n || gemm_ready) weight_m <= '0;
    else if (requant && cnt == dim_p - 1'b1) weight_m <= weight_m + A_W'(N) * weight_dm;  // 乘以常數 N：移位就好
  end
  for (genvar c = 0; c < N; c++) begin : g_w
    assign wbuf_addr[c] = weights_at + weight_k + weight_m + A_W'(group_out) + A_W'(c) * weight_dm;
    assign weight[c]    = wbuf_data[c];
  end

  // ---- 每個通道的 m、s、bias：這一塊 M 的第一次載入時，一個週期讀一個通道（12 位元組）進暫存器 ----
  logic [A_W-1:0] param_at;
  assign param_at = A_W'(12) * (A_W'(group_out) + A_W'(m_base) + A_W'(cnt));  // × 12 = × 8 ＋ × 4
  logic [31:0] word[3];
  for (genvar b = 0; b < 12; b++) begin : g_p
    assign wbuf_addr[N+b]       = param_at + A_W'(b);
    assign word[b/4][8*(b%4)+:8] = wbuf_data[N+b];  // 小端序，和檔案、RISC-V 一樣
  end
  always_ff @(posedge clk) begin
    if (loading && k_base == 0) begin
      mult[cnt[ROW_W-1:0]]  <= word[0];
      shift[cnt[ROW_W-1:0]] <= word[1][5:0];
      bias[cnt[ROW_W-1:0]]  <= word[2];
    end
  end

  // ---- 輸出：第 cnt 個位置、第 group_out + m_base 個通道起的 N 個 ----
  logic [A_W-1:0] out_row;  // cnt × C_out
  always_ff @(posedge clk) begin
    if (!requant) out_row <= '0;
    else out_row <= out_row + out_channels;
  end
  assign acc_addr = out_row + A_W'(group_out) + A_W'(m_base);
  // 位址也跟著值走過一樣多排的正反器：int8 出來的那個週期，它的位址也剛好到。
  logic [A_W-1:0] addr_q[npu_pkg::RQ_STAGES];
  always_ff @(posedge clk) begin
    addr_q[0] <= acc_addr;
    for (int i = 1; i < npu_pkg::RQ_STAGES; i++) addr_q[i] <= addr_q[i-1];
  end
  assign obuf_addr = addr_q[npu_pkg::RQ_STAGES-1];
  for (genvar c = 0; c < N; c++) begin : g_out
    assign obuf_data[c] = out_data[c];  // 緩衝區只管位元組，不管有沒有號
  end
endmodule
