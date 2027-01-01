// IBUF：一個週期給 N 個不相干的位址，各讀一個位元組（docs/npu-spec.md 第 2 節）。
//
// 一塊 SRAM 一個週期只讀得了兩列，N 列輸入卻各要各的。做法最直接的一種：同一份資料抄 N / 2 份，一份給兩列用。
// 寫的時候每一份都寫一樣的東西，讀的時候互不相干，永遠不用排隊。代價是面積：8 KiB 的資料用掉 32 KiB 的 SRAM。
//
//   寫（DMA，一次 8 個位元組，位址是 8 的倍數）─┬─▶ 第 0 份（4 塊）─▶ 第 0、1 列
//                                            ├─▶ 第 1 份（4 塊）─▶ 第 2、3 列
//                                            └─▶ …
//
// 位址 [3:2] 選 4 塊裡的哪一塊，[1:0] 選那 4 個位元組裡的哪一個，其餘是第幾列。
// 這個週期給位址，下一個週期 rd_data 出來，只停那一個週期：用的人要馬上存進正反器。正在寫的時候不能讀。
module lane_buffer #(
    parameter  int unsigned N   = npu_pkg::ARRAY_N,  // 要是偶數
    localparam int unsigned A_W = npu_pkg::BUF_AW,
    localparam int unsigned R_W = A_W - 4
) (
    input  logic           clk,
    input  logic           we[8],        // 第 i 個位元組要不要寫
    input  logic [A_W-1:0] wr_addr,      // 第 i 個位元組寫到 wr_addr + i；低 3 位元是 0
    input  logic [    7:0] wr_data[8],
    input  logic [A_W-1:0] rd_addr[N],
    output logic [    7:0] rd_data[N]
);
  logic writing;
  logic [3:0] mask[2];      // 這 8 個位元組分給兩塊，一塊 4 個
  logic [31:0] word[2];
  always_comb begin
    for (int h = 0; h < 2; h++) begin
      for (int i = 0; i < 4; i++) begin
        mask[h][i]      = we[4*h+i];
        word[h][8*i+:8] = wr_data[4*h+i];
      end
    end
    writing = |mask[0] || |mask[1];
  end

  logic [3:0] at_q[N];  // 位址的低 4 位元也晚一個週期：SRAM 的值出來時，才知道要選哪一個位元組
  always_ff @(posedge clk) for (int r = 0; r < N; r++) at_q[r] <= rd_addr[r][3:0];

  for (genvar k = 0; k < N / 2; k++) begin : g_copy
    logic [31:0] dout0[4], dout1[4];
    for (genvar b = 0; b < 4; b++) begin : g_bank
      logic write_here;
      assign write_here = writing && wr_addr[3] == 1'(b / 2);
      sram_1rw1r u_sram (
          .clk,
          .csb0  (!(writing ? write_here : rd_addr[2*k][3:2] == 2'(b))),
          .web0  (!writing),
          .wmask0(mask[b%2]),
          .addr0 (writing ? wr_addr[4+:R_W] : rd_addr[2*k][4+:R_W]),
          .din0  (word[b%2]),
          .dout0 (dout0[b]),
          .csb1  (writing || rd_addr[2*k+1][3:2] != 2'(b)),
          .addr1 (rd_addr[2*k+1][4+:R_W]),
          .dout1 (dout1[b])
      );
    end
    assign rd_data[2*k]   = dout0[at_q[2*k][3:2]][8*at_q[2*k][1:0]+:8];
    assign rd_data[2*k+1] = dout1[at_q[2*k+1][3:2]][8*at_q[2*k+1][1:0]+:8];
  end
  /* verilator lint_off UNUSEDSIGNAL */
  logic [2:0] unused;
  assign unused = wr_addr[2:0];  // 一定是 0（rtl/sva/npu_core_sva.sv 檢查）
  /* verilator lint_on UNUSEDSIGNAL */
endmodule
