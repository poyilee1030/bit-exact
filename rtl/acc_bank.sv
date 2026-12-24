// 累加器（docs/npu-spec.md 第 1、4 節）：N 行，每行 ROWS 個值，第 c 行的第 p 個值累加輸出 (p, m_base + c)。
//
// 每一行是自己的一塊小記憶體，因為 N 行在同一個週期寫的列都不一樣：陣列的出口也是斜的，第 c 行晚 c 個週期。
// 讀是組合邏輯（給位址，同一個週期就有值），寫在上升緣。所以「讀出來、加上去、寫回去」一個週期做完。
module acc_bank #(
    parameter int unsigned N      = npu_pkg::ARRAY_N,
    parameter int unsigned ROWS   = npu_pkg::ACC_ROWS,
    parameter int unsigned PSUM_W = 19,
    localparam int unsigned A_W   = $clog2(ROWS)
) (
    input  logic                              clk,
    input  logic                              rst_n,
    input  logic                              rewind,       // 每一塊開始前：各行的寫入位址回到 0
    input  logic                              first,        // 第一塊 K：以 bias 為初值，不讀舊的值
    input  logic signed [               31:0] bias[N],
    input  logic                              in_valid[N],
    input  logic signed [         PSUM_W-1:0] in_psum[N],
    input  logic        [            A_W-1:0] rd_row,       // 再量化時讀哪一列（一次讀 N 行）
    output logic signed [npu_pkg::ACC_W-1:0]  rd_acc[N]
);
  localparam int unsigned ACC_W = npu_pkg::ACC_W;

  for (genvar c = 0; c < N; c++) begin : g_col
    logic signed [ACC_W-1:0] mem[ROWS];  // 記憶體陣列。不重置：第一塊 K 一定先寫過才會被讀
    logic        [  A_W-1:0] wr_row;     // 這一行下一個結果是第幾列（結果照 p 的順序出來，數就好）
    logic signed [ACC_W-1:0] base;

    assign base = first ? ACC_W'(bias[c]) : mem[wr_row];

    always_ff @(posedge clk) begin
      if (!rst_n || rewind) wr_row <= '0;
      else if (in_valid[c]) wr_row <= wr_row + 1'b1;
      if (in_valid[c]) mem[wr_row] <= base + ACC_W'(in_psum[c]);
    end

    assign rd_acc[c] = mem[rd_row];
  end
endmodule
