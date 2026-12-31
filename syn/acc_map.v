// Yosys 的 techmap：把 acc_bank 裡的記憶體（256 × 33，兩讀一寫）換成黑盒子 acc_ram（syn/acc_ram.sv）。
// 大小或埠數不是這樣的記憶體不換，留給 Yosys 展開成正反器。
module \$mem_v2 (RD_CLK, RD_EN, RD_ARST, RD_SRST, RD_ADDR, RD_DATA, WR_CLK, WR_EN, WR_ADDR, WR_DATA);
  parameter MEMID = "";
  parameter signed SIZE = 4;
  parameter signed OFFSET = 0;
  parameter signed ABITS = 2;
  parameter signed WIDTH = 8;
  parameter signed INIT = 1'bx;
  parameter signed RD_PORTS = 1;
  parameter RD_CLK_ENABLE = 1'b1;
  parameter RD_CLK_POLARITY = 1'b1;
  parameter RD_TRANSPARENCY_MASK = 1'b0;
  parameter RD_COLLISION_X_MASK = 1'b0;
  parameter RD_WIDE_CONTINUATION = 1'b0;
  parameter RD_CE_OVER_SRST = 1'b0;
  parameter RD_ARST_VALUE = 1'b0;
  parameter RD_SRST_VALUE = 1'b0;
  parameter RD_INIT_VALUE = 1'b0;
  parameter signed WR_PORTS = 1;
  parameter WR_CLK_ENABLE = 1'b1;
  parameter WR_CLK_POLARITY = 1'b1;
  parameter WR_PRIORITY_MASK = 1'b0;
  parameter WR_WIDE_CONTINUATION = 1'b0;

  input [RD_PORTS-1:0] RD_CLK, RD_EN, RD_ARST, RD_SRST;
  input [RD_PORTS*ABITS-1:0] RD_ADDR;
  output [RD_PORTS*WIDTH-1:0] RD_DATA;
  input [WR_PORTS-1:0] WR_CLK;
  input [WR_PORTS*WIDTH-1:0] WR_EN, WR_DATA;
  input [WR_PORTS*ABITS-1:0] WR_ADDR;

  generate
    if (SIZE == 256 && WIDTH == 33 && ABITS == 8 && RD_PORTS == 2 && WR_PORTS == 1 && RD_CLK_ENABLE == 0)
      acc_ram _TECHMAP_REPLACE_ (
          .clk(WR_CLK), .we(WR_EN[0]), .wr_addr(WR_ADDR), .wr_data(WR_DATA),
          .rd_addr0(RD_ADDR[7:0]), .rd_data0(RD_DATA[32:0]), .rd_addr1(RD_ADDR[15:8]), .rd_data1(RD_DATA[65:33])
      );
    else wire _TECHMAP_FAIL_ = 1'b1;
  endgenerate
endmodule
