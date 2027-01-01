// N×N 的 weight-stationary MAC 陣列（docs/npu-spec.md 4.1）。輸入往右傳、部分和往下傳，每個週期各走一格。
//
// 外面怎麼用（控制在 Step 23 的 gemm_ctrl）：
//   1. 載入：load = 1 而且 load_at = i，把這一塊權重的第 i 列放在 load_w，共 N 個週期。load_column = 1 時改成一次一行：
//      權重在 SRAM 裡怎麼排，決定一個週期拿得到相鄰的哪 N 個（npu_compute.sv）。
//   2. 流過：in_valid = 1，一個週期放進一整個輸入向量 in_x[0..N−1]。斜切（第 r 列晚 r 個週期）由裡面的 skew_delay 做。
//   3. 排空：最後一個向量進來之後，再等 2N − 2 個週期才能載入下一塊；太早換權重，還在路上的向量會乘到新的權重。
//   第 p 個向量在第 c 行的結果，在它進來之後第 (N−1) + c 個週期出現在 out_psum[c]，那時 out_valid[c] = 1。
module mac_array #(
    parameter  int unsigned N      = npu_pkg::ARRAY_N,  // 要 >= 2
    localparam int unsigned ROW_W  = $clog2(N),
    // 一行最多累加 N 個 w × x'。|w × x'| <= 128 × 255 = 32640 < 2^15，所以一個積要 16 位元有號數；
    // N 個加起來再多 log2(N) 個位元。N = 8 時是 19。
    localparam int unsigned PSUM_W = 16 + $clog2(N)
) (
    input  logic                              clk,
    input  logic                              rst_n,
    input  logic                              load,
    input  logic                              load_column,
    input  logic        [          ROW_W-1:0] load_at,
    input  logic signed [npu_pkg::INT8_W-1:0] load_w[N],
    input  logic                              in_valid,
    input  logic signed [npu_pkg::XOFF_W-1:0] in_x[N],
    output logic                              out_valid[N],
    output logic signed [         PSUM_W-1:0] out_psum[N],
    output logic signed [         PSUM_W-1:0] mac[N][N]     // 每個 PE 這個週期的結果：給測試逐週期比，上層不接
);
  // 第 r 列晚 r 個週期（Step 20 的延遲線）。
  logic signed [npu_pkg::XOFF_W-1:0] skewed[N];
  skew_delay #(.N(N)) u_skew (.clk, .rst_n, .d(in_x), .q(skewed));

  // PE 之間的線。x 多一行、psum 多一列：邊界的 PE 和中間的 PE 就能用同一種接法。
  logic signed [npu_pkg::XOFF_W-1:0] x[N][N+1];     // x[r][c] 進 PE(r, c)，x[r][c+1] 從它出來
  logic signed [         PSUM_W-1:0] psum[N+1][N];  // psum[r][c] 進 PE(r, c)，psum[r+1][c] 從它出來

  for (genvar r = 0; r < N; r++) begin : g_row
    assign x[r][0] = skewed[r];
    for (genvar c = 0; c < N; c++) begin : g_col
      pe #(.PSUM_W(PSUM_W)) u_pe (
          .clk,
          .rst_n,
          .load    (load && load_at == ROW_W'(load_column ? c : r)),  // 只有被點到名的那一列（行）會換權重
          .w_in    (load_w[load_column ? r : c]),
          .x_in    (x[r][c]),
          .psum_in (psum[r][c]),
          .x_out   (x[r][c+1]),
          .mac     (mac[r][c]),
          .psum_out(psum[r+1][c])
      );
    end
  end

  // 「有效」跟著資料走同樣多個週期：第 c 行的結果晚 (N−1) + c 個週期。
  // 資料的正反器裡可能是舊東西，分得出真假的只有這一條 1 位元的延遲線。
  logic [2*N-3:0] valid_q;  // valid_q[i]：i + 1 個週期之前的 in_valid
  always_ff @(posedge clk) begin
    if (!rst_n) valid_q <= '0;
    else valid_q <= {valid_q[2*N-4:0], in_valid};
  end

  for (genvar c = 0; c < N; c++) begin : g_out
    assign psum[0][c]   = '0;  // 最上面一列沒有上一個 PE
    assign out_psum[c]  = mac[N-1][c];
    assign out_valid[c] = valid_q[N-2+c];
  end
endmodule
