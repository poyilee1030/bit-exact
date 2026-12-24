// 緩衝區：一塊位元組記憶體，RD 個讀取埠、一次最多寫 WR 個相鄰的位元組（docs/npu-spec.md 1.3）。
//
// 讀是組合邏輯（給位址，同一個週期就有值），寫在上升緣（決策 D100）。
// 「埠」就是「同一個週期可以給幾個不相干的位址」。C++ 的 std::vector 沒有這個限制，一個迴圈裡愛讀幾次就讀幾次；
// 硬體的每一個埠都是真的電路，要先說好有幾個。
module byte_buffer #(
    parameter  int unsigned BYTES = npu_pkg::BUF_BYTES,
    parameter  int unsigned RD    = npu_pkg::ARRAY_N,
    parameter  int unsigned WR    = npu_pkg::BUS_BYTES,
    localparam int unsigned A_W   = $clog2(BYTES)
) (
    input  logic           clk,
    input  logic           we[WR],       // 第 i 個位元組要不要寫
    input  logic [A_W-1:0] wr_addr,      // 第 i 個位元組寫到 wr_addr + i
    input  logic [    7:0] wr_data[WR],
    input  logic [A_W-1:0] rd_addr[RD],
    output logic [    7:0] rd_data[RD]
);
  logic [7:0] mem[BYTES];

  always_ff @(posedge clk) begin
    for (int i = 0; i < WR; i++) if (we[i]) mem[wr_addr + A_W'(i)] <= wr_data[i];
  end

  for (genvar i = 0; i < RD; i++) begin : g_rd
    assign rd_data[i] = mem[rd_addr[i]];
  end
endmodule
