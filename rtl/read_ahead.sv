// 往外搬之前先把值讀好（docs/npu-spec.md 第 9 節）。
//
// 外部記憶體說「這一筆我收了」（pop）的那個週期，值要已經擺在那裡；SRAM 卻要先給位址，隔一個週期才有值，而且只停一個週期。
// 所以先讀：讀回來的值排進兩格的小隊伍，隊伍的第一格就是擺出去的那一筆。
//
//   有幾筆在路上或在隊伍裡？不到 2 筆（這個週期被收走的不算）就再讀下一筆。
//
// 每個週期收一筆時，隊伍裡一筆、路上一筆，中間不會斷；外部記憶體停下來時，兩格都放得下，不會掉。
module read_ahead #(
    localparam int unsigned BUS = npu_pkg::BUS_BYTES,
    localparam int unsigned A_W = npu_pkg::BUF_AW
) (
    input  logic           clk,
    input  logic           rst_n,
    input  logic           run,           // 往外搬的期間一直是 1；放下之後，下一次從位址 0 重新開始
    input  logic           pop,           // 這個週期收走第一筆
    output logic           valid,         // data 是可以收的一筆
    output logic [    7:0] data[BUS],
    output logic           rd_en,         // 這個週期讀 rd_addr 起的 8 個位元組，下一個週期出現在 rd_data
    output logic [A_W-1:0] rd_addr,
    input  logic [    7:0] rd_data[BUS]
);
  logic coming;        // 上一個週期讀的，這個週期在 rd_data
  logic [1:0] count;   // 隊伍裡有幾筆：0、1、2
  logic [7:0] second[BUS];
  logic [1:0] left;    // 收走之後剩幾筆
  assign left  = count - 2'(pop);
  assign valid = count != 0;
  assign rd_en = run && left + 2'(coming) < 2'd2;

  always_ff @(posedge clk) begin
    if (!rst_n || !run) begin
      coming  <= 1'b0;
      count   <= '0;
      rd_addr <= '0;
    end else begin
      coming <= rd_en;
      count  <= left + 2'(coming);
      if (rd_en) rd_addr <= rd_addr + A_W'(BUS);
    end
    for (int i = 0; i < BUS; i++) begin
      if (coming && left == 0) data[i] <= rd_data[i];       // 隊伍空了：直接站第一格
      else if (pop) data[i] <= second[i];                   // 第一格走了：第二格往前
      if (coming) second[i] <= rd_data[i];
    end
  end
endmodule
