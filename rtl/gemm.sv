// 矩陣乘法引擎（docs/npu-spec.md 第 4 節）：Y = X' × W ＋ bias，再量化成 int8。週期數 = G(P, K, M)。
//
//   權重、輸入 ──▶ mac_array ──▶ acc_bank ──▶ N 個 requant ──▶ 輸出
//        ▲              ▲             ▲              ▲
//        └──────────────┴─ gemm_ctrl ─┴──────────────┘
//
// 資料放在哪裡，這個模組不管：它說「我要第 k_base + r 列的權重」「第 p 個向量」，外面在同一個週期把值放上來
// （緩衝區與位址產生在 Step 24）。只有輸入的第 0 列例外：lead = 1 時就要放上「下一個」向量，這裡先存進正反器。
// 它是唯一直接進 PE 的一列，不先存的話，讀記憶體和乘加會擠在同一個週期；其他列本來就要在斜切延遲線裡等。
// 超出 K 的列、超出 M 的行，外面放什麼都沒關係：這裡自己換成 0。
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
    output logic                              ready,
    output logic                              done,

    // 現在做到哪裡：外面照這幾個值把資料放上來
    output logic                              loading,
    output logic                              streaming,
    output logic                              lead,        // 下一個週期要流過一個向量
    output logic                              requant,     // 第 cnt 個位置的累加值讀出來，送進再量化
    output logic        [            P_W-1:0] cnt,
    output logic        [            K_W-1:0] k_base,
    output logic        [            M_W-1:0] m_base,

    input  logic signed [npu_pkg::INT8_W-1:0] weight[N],   // loading：W[k_base + cnt][m_base + c]
    input  logic signed [npu_pkg::XOFF_W-1:0] x[N],        // streaming：X'[cnt][k_base + r]；第 0 列看 lead，早一個週期
    input  logic signed [               31:0] bias[N],     // 整個 m_base 期間：第 m_base + c 個通道的參數
    input  logic signed [               31:0] mult[N],
    input  logic signed [                5:0] shift[N],
    input  logic signed [npu_pkg::INT8_W-1:0] zp,
    input  logic signed [npu_pkg::INT8_W-1:0] act_min,
    input  logic signed [npu_pkg::INT8_W-1:0] act_max,

    output logic                              acc_valid[N], // requant：讀的是第 m_base + c 個通道（超出 M 的是 0）
    output logic signed [ npu_pkg::ACC_W-1:0] out_acc[N],   // 再量化之前的累加值：除錯與測試用
    output logic                              out_valid[N], // RQ_STAGES 個週期之後：同一個位置的 int8 出來了
    output logic signed [npu_pkg::INT8_W-1:0] out_data[N],
    output logic                              overflow      // 這個週期有一個有效的累加值超出 int32
);
  // 下面有幾個輸出腳故意不接（只給各模組自己的測試看）：寫成 .mac() 明說不接，並關掉「空的接腳」這一條警告。
  /* verilator lint_off PINCONNECTEMPTY */
  gemm_ctrl #(.N(N)) u_ctrl (.*);

  // 超出 K 的列、超出 M 的行補 0。
  logic row_on[N], col_on[N];
  for (genvar i = 0; i < N; i++) begin : g_mask
    assign row_on[i] = (K_W + 1)'(k_base) + (K_W + 1)'(i) < (K_W + 1)'(dim_k);
    assign col_on[i] = (M_W + 1)'(m_base) + (M_W + 1)'(i) < (M_W + 1)'(dim_m);
  end

  logic signed [npu_pkg::INT8_W-1:0] load_w[N];
  logic signed [npu_pkg::XOFF_W-1:0] in_x[N], x0_q;
  always_comb begin
    for (int i = 0; i < N; i++) begin
      load_w[i] = row_on[cnt[ROW_W-1:0]] && col_on[i] ? weight[i] : '0;
      in_x[i]   = i == 0 ? x0_q : row_on[i] ? x[i] : '0;
    end
  end
  always_ff @(posedge clk) x0_q <= x[0];  // 第 0 列一定在 K 裡面

  logic                     psum_valid[N];
  logic signed [PSUM_W-1:0] psum[N];
  mac_array #(.N(N)) u_array (
      .clk, .rst_n,
      .load(loading), .load_row(cnt[ROW_W-1:0]), .load_w,
      .in_valid(streaming), .in_x,
      .out_valid(psum_valid), .out_psum(psum), .mac()
  );

  acc_bank #(.N(N), .PSUM_W(PSUM_W)) u_acc (
      .clk, .rst_n,
      .rewind(loading), .first(k_base == 0), .bias,
      .in_valid(psum_valid), .in_psum(psum),
      .rd_row(cnt[A_W-1:0]), .rd_acc(out_acc)
  );

  logic over[N];
  for (genvar c = 0; c < N; c++) begin : g_requant
    requant u_requant (
        .clk,
        .acc(out_acc[c][31:0]), .mult(mult[c]), .shift(shift[c]), .zp, .act_min, .act_max,
        .shifted(), .high(), .scaled(), .result(out_data[c])
    );
    assign acc_valid[c] = requant && col_on[c];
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
