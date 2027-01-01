// 一塊 SRAM：ROWS 列、一列 32 位元，兩個埠。接腳和時序照 SkyWater 130 現成的 sky130_sram_*_1rw1r_32x*_8（docs/npu-spec.md 第 2 節）。
//
//   埠 0：一個週期讀一列，或寫一列（wmask0 選哪幾個位元組要寫）
//   埠 1：一個週期讀一列
//
// 和 logic [31:0] mem[ROWS]; assign d = mem[addr]; 差在兩件事，整個 NPU 的排程都是為了這兩件事改的：
//   1. 一個週期最多給兩個位址。要更多就得多放幾塊。
//   2. 位址在上升緣被收進去，值在「下一個」週期才出來，而且是那個週期的後半；再下一個上升緣就沒了，用的人要自己存。
//
// csb、web 是低電位有效（0 = 要），和那幾塊 SRAM 一樣。合成時這個模組整個換成真的那一塊（scripts/synth.py），這裡只描述行為。
// 真的 SRAM 沒被選到、或兩個埠同時寫和讀同一列時，輸出是什麼沒有保證。這裡故意給垃圾值 JUNK：誰用了不該用的值，答案就會錯。
module sram_1rw1r #(
    parameter  int unsigned ROWS = npu_pkg::SRAM_ROWS,
    localparam int unsigned A_W  = $clog2(ROWS)
) (
    input  logic           clk,
    input  logic           csb0,
    input  logic           web0,
    input  logic [    3:0] wmask0,
    input  logic [A_W-1:0] addr0,
    input  logic [   31:0] din0,
    output logic [   31:0] dout0,
    input  logic           csb1,
    input  logic [A_W-1:0] addr1,
    output logic [   31:0] dout1
);
  localparam logic [31:0] JUNK = 32'hA5C3_96E1;
  logic [31:0] mem[ROWS];

  always_ff @(posedge clk) begin
    if (!csb0 && !web0) for (int i = 0; i < 4; i++) if (wmask0[i]) mem[addr0][8*i+:8] <= din0[8*i+:8];
    dout0 <= !csb0 && web0 ? mem[addr0] : JUNK;
    dout1 <= !csb1 && !(!csb0 && !web0 && addr0 == addr1) ? mem[addr1] : JUNK;
  end
endmodule
