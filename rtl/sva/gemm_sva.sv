// rtl/gemm.sv 的斷言：超出 K、M 的部分不能影響答案（docs/npu-spec.md 4.1「補 0」）。讀法見 rtl/sva/dma_sva.sv 的開頭。
module gemm_sva #(
    parameter int unsigned N   = npu_pkg::ARRAY_N,
    parameter int unsigned K_W = npu_pkg::K_W,
    parameter int unsigned M_W = npu_pkg::M_W
) (
    input logic                              clk,
    input logic                              rst_n,
    input logic                              loading,      // 以下五個是「後面」的時間
    input logic                              streaming,
    input logic                              requant,
    input logic        [            K_W-1:0] dim_k,
    input logic        [            M_W-1:0] dim_m,
    input logic        [            K_W-1:0] k_base,
    input logic        [            M_W-1:0] m_base,
    input logic                              load_column,
    input logic        [     $clog2(N)-1:0] load_at,
    input logic signed [npu_pkg::INT8_W-1:0] load_w[N],
    input logic signed [npu_pkg::XOFF_W-1:0] in_x[N],
    input logic                              psum_valid[N],
    input logic                              acc_valid[N],
    input logic                              out_valid[N]
);
  default clocking @(posedge clk); endclocking
  default disable iff (!rst_n);

  base_in_range : assert property (loading || streaming || requant |-> k_base < dim_k && m_base < dim_m)
    else $error("這一塊的起點已經超出 K 或 M");

  for (genvar i = 0; i < N; i++) begin : g
    column_beyond_m_not_written : assert property (acc_valid[i] |-> $past(requant && 32'(m_base) + i < 32'(dim_m), npu_pkg::RD_STAGES))
      else $error("超出 M 的行（第 %0d 行）送進了再量化", i);
    // 「有效」要和值一起走過管線：早一個或晚一個週期，寫進 OBUF 的就是別的位置的值。
    valid_travels_with_data : assert property (acc_valid[i] |-> ##(npu_pkg::RQ_STAGES) out_valid[i])
      else $error("第 %0d 行送進再量化的值，RQ_STAGES 個週期之後沒有寫出去", i);
    nothing_else_is_written : assert property (out_valid[i] |-> $past(acc_valid[i], npu_pkg::RQ_STAGES))
      else $error("第 %0d 行寫了輸出，但 RQ_STAGES 個週期之前沒有送值進再量化", i);
    // load_w[i] 要放到第幾列、第幾行，看這次是一次一列還是一次一行。
    column_beyond_m_is_zero : assert property (loading && 32'(m_base) + (load_column ? 32'(load_at) : i) >= 32'(dim_m) |-> load_w[i] == 0)
      else $error("超出 M 的行載入的權重不是 0（第 %0d 個）", i);
    weight_beyond_k_is_zero : assert property (loading && 32'(k_base) + (load_column ? i : 32'(load_at)) >= 32'(dim_k) |-> load_w[i] == 0)
      else $error("超出 K 的列載入的權重不是 0（第 %0d 個）", i);
    row_beyond_k_is_zero : assert property (streaming && 32'(k_base) + i >= 32'(dim_k) |-> in_x[i] == 0)
      else $error("超出 K 的列（第 %0d 列）送的輸入不是 0", i);
    // 累加器還在寫就去讀，讀到的可能是還沒加完的值。
    accumulate_before_requant : assert property (requant |-> !psum_valid[i])
      else $error("再量化開始了，第 %0d 行的部分和還在寫進累加器", i);
  end
endmodule
