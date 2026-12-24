// rtl/npu_core.sv 的斷言：一層的五段照順序走（docs/npu-spec.md 第 7、9 節）。讀法見 rtl/sva/dma_sva.sv 的開頭。
module npu_core_sva #(
    parameter int unsigned N     = npu_pkg::ARRAY_N,
    parameter int unsigned CFG_W = 1
) (
    input logic             clk,
    input logic             rst_n,
    input logic             start,
    input logic             ready,
    input logic             done,
    input logic [      2:0] stage,
    input logic             mem_req,
    input logic             mem_write,
    input logic             obuf_we[N],
    input logic [CFG_W-1:0] cfg          // 層的設定，全部接在一起
);
  localparam logic [2:0] IDLE = 0, START = 1, RECORD = 2, INPUT = 3, COMPUTE = 4, OUTPUT = 5;
  default clocking @(posedge clk); endclocking
  default disable iff (!rst_n);

  start_makes_busy : assert property (start && ready |=> !ready && stage == START)
    else $error("start 之後的下一個週期應該是忙的，而且在第一段");

  done_one_cycle : assert property (done |=> !done && ready)
    else $error("done 應該只亮一個週期，下一個週期就閒下來");

  done_when_busy : assert property (done |-> !ready && stage == OUTPUT)
    else $error("done 應該在寫輸出的最後一個週期");

  start_takes_4 : assert property (stage != START ##1 stage == START |-> (stage == START)[*4] ##1 stage == RECORD)
    else $error("啟動應該剛好 4 個週期（C_START），接著讀層紀錄");

  // 只能往下一段走，不能跳、不能回頭。寫成「每個週期 |=> 不變，或往下一段」而不是「$changed(stage) |-> …」：
  // disable iff 只取消「正在檢查的這一次」，後者在重置放開的那個週期會拿重置之前的 $past 來比，誤報。
  stages_in_order : assert property (1'b1 |=> $stable(stage) || stage == ($past(stage) == OUTPUT ? IDLE : $past(stage) + 3'd1))
    else $error("五段的順序錯了：從第 %0d 段跳到第 %0d 段", $past(stage), stage);

  dma_only_in_its_stages : assert property (mem_req == (stage == RECORD || stage == INPUT || stage == OUTPUT))
    else $error("不在搬運的那三段，卻舉起了 mem_req（或該搬的時候沒有舉）");

  write_only_in_output : assert property (mem_req |-> mem_write == (stage == OUTPUT))
    else $error("只有寫輸出那一段可以往外部記憶體寫");

  config_is_stable : assert property (!ready || start |=> ready || $stable(cfg))
    else $error("這一層還沒做完，層的設定就變了");

  for (genvar i = 0; i < N; i++) begin : g
    obuf_only_in_compute : assert property (obuf_we[i] |-> stage == COMPUTE)
      else $error("不在計算那一段，卻寫了 OBUF 的第 %0d 個位元組", i);
  end
endmodule
