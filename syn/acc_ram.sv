// 累加器的一行記憶體：256 個 33 位元，兩個讀取埠、一個寫入埠。只給合成用。
//
// rtl/acc_bank.sv 裡就是這樣一塊 mem[ROWS]。合成運算邏輯時，syn/acc_map.v 把它換成這個名字的黑盒子，
// 面積和延遲才能跟運算邏輯分開算；這裡是盒子的內容，單獨合成一次。
module acc_ram (
    input  logic        clk,
    input  logic        we,
    input  logic [ 7:0] wr_addr,
    input  logic [32:0] wr_data,
    input  logic [ 7:0] rd_addr0,
    output logic [32:0] rd_data0,
    input  logic [ 7:0] rd_addr1,
    output logic [32:0] rd_data1
);
  logic [32:0] mem[256];
  always_ff @(posedge clk) if (we) mem[wr_addr] <= wr_data;
  assign rd_data0 = mem[rd_addr0];
  assign rd_data1 = mem[rd_addr1];
endmodule
