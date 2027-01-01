// WBUF、OBUF：一個週期讀或寫一段「相鄰」的位元組，從哪個位址開始都可以（docs/npu-spec.md 第 2 節）。
//
// 4 塊 SRAM 並排，一列共 16 個位元組。從位址 a 開始的 8 個位元組可能跨到下一列：
//
//   位元組      0  1  2  3 │ 4  5  6  7 │ 8  9 10 11 │12 13 14 15
//   第 r 列                │            │       a  a │ a  a  a  a
//   第 r+1 列   a  a       │            │            │
//
// 但是同一塊不會同時要兩列：在 a 前面的那幾塊看下一列，其餘看這一列，一個週期就全部拿得到。
// 拿到的 16 個位元組再轉一圈，第 a 個變成第 0 個（寫的時候反過來轉）。
//
// 埠 0：寫 WR 個，或讀 RD0 個。埠 1：讀 RD1 個。這個週期給位址，下一個週期值出來，只停那一個週期。
// 長度不是 4 的倍數的起點，一段最多 13 個位元組；起點是 4 的倍數時最多 16 個。
module line_buffer #(
    parameter  int unsigned WR  = 8,
    parameter  int unsigned RD0 = 1,
    parameter  int unsigned RD1 = 8,
    localparam int unsigned A_W = npu_pkg::BUF_AW,
    localparam int unsigned R_W = A_W - 4
) (
    input  logic           clk,
    input  logic           we[WR],        // 第 i 個位元組要不要寫
    input  logic [A_W-1:0] wr_addr,       // 第 i 個位元組寫到 wr_addr + i
    input  logic [    7:0] wr_data[WR],
    input  logic           rd0_en,        // 寫的時候不能讀（共用埠 0）
    input  logic [A_W-1:0] rd0_addr,
    output logic [    7:0] rd0_data[RD0],
    input  logic           rd1_en,
    input  logic [A_W-1:0] rd1_addr,
    output logic [    7:0] rd1_data[RD1]
);
  logic writing;
  logic [A_W-3:0] from0, from1;  // 從第幾個「4 個位元組」開始：低 2 位元選哪一塊，其餘是第幾列
  always_comb begin
    writing = 1'b0;
    for (int i = 0; i < WR; i++) writing |= we[i];
  end
  assign from0 = writing ? wr_addr[A_W-1:2] : rd0_addr[A_W-1:2];
  assign from1 = rd1_addr[A_W-1:2];

  // 寫：第 q 格要放第幾個位元組？q − a，繞一圈（4 位元的減法自己會繞）。
  logic [15:0] mask;
  logic [7:0] lane_in[16], lane0[16], lane1[16];
  for (genvar q = 0; q < 16; q++) begin : g_in
    logic [3:0] from;
    assign from = 4'(q) - wr_addr[3:0];
    always_comb begin
      mask[q]    = 1'b0;
      lane_in[q] = wr_data[0];
      for (int i = 0; i < WR; i++) begin
        if (from == 4'(i)) begin
          mask[q]    = we[i];
          lane_in[q] = wr_data[i];
        end
      end
    end
  end

  for (genvar b = 0; b < 4; b++) begin : g_bank
    logic [31:0] din, dout0, dout1;
    for (genvar i = 0; i < 4; i++) begin : g_byte
      assign din[8*i+:8]    = lane_in[4*b+i];
      assign lane0[4*b+i] = dout0[8*i+:8];
      assign lane1[4*b+i] = dout1[8*i+:8];
    end
    // 第 b 塊要看的那一列 = (起點 + 3 − b) ÷ 4：在起點前面的那幾塊，加上去剛好進位到下一列。
    logic [R_W-1:0] row0, row1;
    assign row0 = R_W'((from0 + (A_W - 2)'(3 - b)) >> 2);
    assign row1 = R_W'((from1 + (A_W - 2)'(3 - b)) >> 2);
    sram_1rw1r u_sram (
        .clk,
        .csb0  (!(writing ? |mask[4*b+:4] : rd0_en)),
        .web0  (!writing),
        .wmask0(mask[4*b+:4]),
        .addr0 (row0),
        .din0  (din),
        .dout0,
        .csb1  (!rd1_en),
        .addr1 (row1),
        .dout1
    );
  end

  // 讀：值出來的時候，用上一個週期的起點轉回來。
  logic [3:0] at0_q, at1_q;
  always_ff @(posedge clk) begin
    at0_q <= rd0_addr[3:0];
    at1_q <= rd1_addr[3:0];
  end
  for (genvar i = 0; i < RD0; i++) begin : g_out0
    assign rd0_data[i] = lane0[at0_q+4'(i)];
  end
  for (genvar i = 0; i < RD1; i++) begin : g_out1
    assign rd1_data[i] = lane1[at1_q+4'(i)];
  end
endmodule
