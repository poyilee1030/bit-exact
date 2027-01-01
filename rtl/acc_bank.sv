// 累加器（docs/npu-spec.md 第 1、4 節）：N 行，每行一塊 ROWS 列的 SRAM，第 c 行的第 p 列累加輸出 (p, m_base + c)。
//
// 「讀出來、加上去、寫回去」要用到上一塊 K 存的值，SRAM 卻要先給位址、兩個週期之後才用得到。好在結果照 p 的順序出來，
// 下一個要哪一列早就知道：in_valid 的兩個週期之前（early）就先讀。
//
//   early ─▶ 給位址 ─▶ SRAM 出值、存進 old ─▶ 加上 in_psum、寫回去（in_valid）
//
// 一行一個週期剛好一讀一寫，用掉兩個埠。再量化的時候沒有人在寫，讀的那個埠改聽 rd_row 的。
// 存的是乘積和，不含 bias：|和| <= 8180 × 32640 < 2^28，32 位元一定放得下。bias 在讀出來之後才加（gemm.sv），那時才可能超出 int32。
module acc_bank #(
    parameter int unsigned N      = npu_pkg::ARRAY_N,
    parameter int unsigned ROWS   = npu_pkg::ACC_ROWS,
    parameter int unsigned PSUM_W = 19,
    localparam int unsigned A_W   = $clog2(ROWS)
) (
    input  logic                     clk,
    input  logic                     rst_n,
    input  logic                     rd_rewind,    // 每一塊開始前：先讀的位址回到 0
    input  logic                     wr_rewind,    // 每一塊開始前：寫的位址回到 0
    input  logic                     first,        // 第一塊 K：從 0 開始加，不看舊的值
    input  logic                     early[N],     // 兩個週期之後會有 in_valid
    input  logic                     in_valid[N],
    input  logic signed [PSUM_W-1:0] in_psum[N],
    input  logic                     rd_en,        // 再量化：讀 N 行的第 rd_row 列
    input  logic        [   A_W-1:0] rd_row,
    output logic signed [      31:0] rd_sum[N]     // 兩個週期之後
);
  for (genvar c = 0; c < N; c++) begin : g_col
    logic [A_W-1:0] rd_next, wr_row;  // 下一個要先讀的、下一個要寫的是第幾列
    logic signed [31:0] old, sum;
    logic [31:0] dout1;
    assign sum = (first ? '0 : old) + 32'(in_psum[c]);

    always_ff @(posedge clk) begin
      if (!rst_n || rd_rewind) rd_next <= '0;
      else if (early[c]) rd_next <= rd_next + 1'b1;
      if (!rst_n || wr_rewind) wr_row <= '0;
      else if (in_valid[c]) wr_row <= wr_row + 1'b1;
      old <= dout1;
    end

    /* verilator lint_off PINCONNECTEMPTY */
    sram_1rw1r #(.ROWS(ROWS)) u_sram (
        .clk,
        .csb0(!in_valid[c]), .web0(1'b0), .wmask0(4'hF), .addr0(wr_row), .din0(sum), .dout0(),
        .csb1(!(rd_en || early[c])), .addr1(rd_en ? rd_row : rd_next), .dout1
    );
    /* verilator lint_on PINCONNECTEMPTY */
    assign rd_sum[c] = old;
  end
endmodule
