// 矩陣乘法引擎（docs/npu-spec.md 第 4 節）：Y = X' × W ＋ bias，再量化成 int8。週期數 = G(P, K, M)。
//
//   權重、輸入 ──▶ mac_array ──▶ acc_bank ──▶ 加 bias ──▶ N 個 requant ──▶ 輸出
//        ▲              ▲             ▲                         ▲
//        └──────────────┴─ gemm_ctrl ─┴─────────────────────────┘
//
// 資料放在哪裡，這個模組不管：它說「我要第 k_base + r 列的權重」「第 p 個向量」，外面在第 RD_STAGES 個週期把值放上來
// （緩衝區是 SRAM，給位址到用得到值要兩個週期）。所以這裡有兩個時間：
//
//   前面：gemm_ctrl 的 loading、lead、cnt…，外面照它們給位址。
//   後面：同樣的訊號晚 RD_STAGES 個週期（_d），陣列、累加器、再量化照它們做事。
//
// 前面換到下一塊的時候，後面還在做上一塊的最後兩個週期；兩邊不搶東西，所以塊與塊之間不用等，整次只多 RD_STAGES 個週期。
//
// 輸入的第 0 列早一個週期要（lead）：它是唯一直接進 PE 的一列，要先存一次，不然減 zero point 和乘加會擠在同一個週期；
// 其他列本來就要在斜切延遲線裡等。超出 K 的列、超出 M 的行，外面放什麼都沒關係：這裡自己換成 0。
module gemm #(
    parameter  int unsigned N      = npu_pkg::ARRAY_N,
    localparam int unsigned P_W    = npu_pkg::P_W,
    localparam int unsigned K_W    = npu_pkg::K_W,
    localparam int unsigned M_W    = npu_pkg::M_W,
    localparam int unsigned PSUM_W = 16 + $clog2(N),
    localparam int unsigned ROW_W  = $clog2(N),
    localparam int unsigned A_W    = $clog2(npu_pkg::ACC_ROWS)
) (
    input  logic                              clk,
    input  logic                              rst_n,
    input  logic                              start,
    input  logic        [            P_W-1:0] dim_p,
    input  logic        [            K_W-1:0] dim_k,
    input  logic        [            M_W-1:0] dim_m,
    input  logic                              load_column, // 1：一個週期載入陣列的一行（k 相鄰的 N 個權重）；0：一列（m 相鄰的）
    output logic                              ready,       // 可以接下一次
    output logic                              done,        // 前面的最後一個週期；最後一個 int8 在 RD_STAGES 個週期之後寫出去

    // 前面：現在要哪一筆。外面照這幾個值給位址，值在 RD_STAGES 個週期之後放上來
    output logic                              loading,
    output logic                              streaming,
    output logic                              lead,        // 下一個週期輪到第 cnt 個向量的其他列；第 0 列現在就要
    output logic                              requant,
    output logic        [            P_W-1:0] cnt,
    output logic        [            K_W-1:0] k_base,
    output logic        [            M_W-1:0] m_base,

    input  logic signed [npu_pkg::INT8_W-1:0] weight[N],   // loading：W[k_base + cnt][m_base + i]；load_column 時 W[k_base + i][m_base + cnt]
    input  logic signed [npu_pkg::XOFF_W-1:0] x[N],        // streaming：X'[cnt][k_base + r]；第 0 列看 lead，早一個週期
    input  logic signed [               31:0] bias[N],     // 從後面的第一次載入做完，到後面的再量化做完：第 m_base + c 個通道的參數
    input  logic signed [               31:0] mult[N],
    input  logic signed [                5:0] shift[N],
    input  logic signed [npu_pkg::INT8_W-1:0] zp,
    input  logic signed [npu_pkg::INT8_W-1:0] act_min,
    input  logic signed [npu_pkg::INT8_W-1:0] act_max,

    output logic                              acc_valid[N], // out_acc 是第 m_base + c 個通道的累加值（超出 M 的是 0）
    output logic signed [ npu_pkg::ACC_W-1:0] out_acc[N],   // 加了 bias、再量化之前的累加值：除錯與測試用
    output logic                              out_valid[N], // RQ_STAGES 個週期之後：同一個位置的 int8 出來了
    output logic signed [npu_pkg::INT8_W-1:0] out_data[N],
    output logic                              overflow      // 這個週期有一個有效的累加值超出 int32
);
  // 下面有幾個輸出腳故意不接（只給各模組自己的測試看）：寫成 .mac() 明說不接，並關掉「空的接腳」這一條警告。
  /* verilator lint_off PINCONNECTEMPTY */
  gemm_ctrl #(.N(N)) u_ctrl (.*);

  // ---- 前面 → 後面：同一組訊號晚 RD_STAGES 個週期 ----
  typedef struct packed {
    logic             loading, streaming, requant;
    logic [  P_W-1:0] cnt;
    logic [  K_W-1:0] k_base;
    logic [  M_W-1:0] m_base;
  } step_t;
  step_t now, step_q[npu_pkg::RD_STAGES], d;
  assign now = '{loading, streaming, requant, cnt, k_base, m_base};
  assign d   = step_q[npu_pkg::RD_STAGES-1];
  always_ff @(posedge clk) begin
    for (int i = 0; i < npu_pkg::RD_STAGES; i++) begin
      step_q[i] <= i == 0 ? now : step_q[i-1];
      if (!rst_n) {step_q[i].loading, step_q[i].streaming, step_q[i].requant} <= '0;
    end
  end

  // 超出 K 的列、超出 M 的行補 0。
  logic row_on[N], col_on[N];
  for (genvar i = 0; i < N; i++) begin : g_mask
    assign row_on[i] = (K_W + 1)'(d.k_base) + (K_W + 1)'(i) < (K_W + 1)'(dim_k);
    assign col_on[i] = (M_W + 1)'(d.m_base) + (M_W + 1)'(i) < (M_W + 1)'(dim_m);
  end

  logic [ROW_W-1:0] load_at;
  logic signed [npu_pkg::INT8_W-1:0] load_w[N];
  logic signed [npu_pkg::XOFF_W-1:0] in_x[N], x0_q;
  assign load_at = d.cnt[ROW_W-1:0];
  always_comb begin
    for (int i = 0; i < N; i++) begin
      load_w[i] = (load_column ? row_on[i] && col_on[load_at] : row_on[load_at] && col_on[i]) ? weight[i] : '0;
      in_x[i]   = i == 0 ? x0_q : row_on[i] ? x[i] : '0;
    end
  end
  always_ff @(posedge clk) x0_q <= x[0];  // 第 0 列一定在 K 裡面

  logic                     psum_valid[N], psum_early[N];
  logic signed [PSUM_W-1:0] psum[N];
  mac_array #(.N(N)) u_array (
      .clk, .rst_n,
      .load(d.loading), .load_column, .load_at, .load_w,
      .in_valid(d.streaming), .in_x,
      .out_valid(psum_valid), .out_psum(psum), .mac()
  );
  // 累加器也是 SRAM，要早 RD_STAGES 個週期知道「快有結果了」：陣列裡那條有效線，用前面的 streaming 再走一次就是。
  logic [2*N-3:0] early_q;
  always_ff @(posedge clk) early_q <= rst_n ? {early_q[2*N-4:0], streaming} : '0;
  for (genvar c = 0; c < N; c++) begin : g_early
    assign psum_early[c] = early_q[N-2+c];
  end

  logic signed [31:0] sum[N];
  acc_bank #(.N(N), .PSUM_W(PSUM_W)) u_acc (
      .clk, .rst_n,
      .rd_rewind(loading), .wr_rewind(d.loading), .first(d.k_base == 0),
      .early(psum_early), .in_valid(psum_valid), .in_psum(psum),
      .rd_en(d.requant), .rd_row(d.cnt[A_W-1:0]), .rd_sum(sum)
  );

  // 讀累加器也要 RD_STAGES 個週期：這幾個通道要不要寫，跟著等。m_base 在管線清空之前不會變。
  logic [npu_pkg::RD_STAGES-1:0] reading_q;
  always_ff @(posedge clk) reading_q <= rst_n ? {reading_q[npu_pkg::RD_STAGES-2:0], d.requant} : '0;

  logic over[N];
  for (genvar c = 0; c < N; c++) begin : g_requant
    assign out_acc[c] = npu_pkg::ACC_W'(sum[c]) + npu_pkg::ACC_W'(bias[c]);
    requant u_requant (
        .clk,
        .acc(out_acc[c][31:0]), .mult(mult[c]), .shift(shift[c]), .zp, .act_min, .act_max,
        .shifted(), .high(), .scaled(), .result(out_data[c])
    );
    assign acc_valid[c] = reading_q[npu_pkg::RD_STAGES-1] && col_on[c];
    // 「這個值有效」跟著值一起走過四排正反器：值到哪裡，它就到哪裡。
    logic [npu_pkg::RQ_STAGES-1:0] valid_q;
    always_ff @(posedge clk) begin
      if (!rst_n) valid_q <= '0;
      else valid_q <= {valid_q[npu_pkg::RQ_STAGES-2:0], acc_valid[c]};
    end
    assign out_valid[c] = valid_q[npu_pkg::RQ_STAGES-1];
    // 33 位元放得進 int32：最高兩個位元相同（多出來的那個只是符號的重複）。
    assign over[c] = acc_valid[c] && out_acc[c][32] != out_acc[c][31];
  end
  always_comb begin
    overflow = 1'b0;
    for (int c = 0; c < N; c++) overflow |= over[c];
  end
endmodule
