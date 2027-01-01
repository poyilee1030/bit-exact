// rtl/sram_1rw1r.sv 的斷言：真的 SRAM 沒有保證的事，我們的排程不能碰到。讀法見 rtl/sva/dma_sva.sv 的開頭。
module sram_sva #(
    parameter int unsigned A_W = 9
) (
    input logic           clk,
    input logic           csb0,
    input logic           web0,
    input logic [A_W-1:0] addr0,
    input logic           csb1,
    input logic [A_W-1:0] addr1
);
  default clocking @(posedge clk); endclocking

  no_read_while_writing : assert property (!csb0 && !web0 && !csb1 |-> addr0 != addr1)
    else $error("一個埠在寫第 %0d 列，另一個埠同時讀它：讀到什麼沒有保證", addr0);
endmodule
