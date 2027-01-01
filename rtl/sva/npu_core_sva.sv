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
    input logic             refused,
    input logic [      2:0] stage,
    input logic             mem_req,
    input logic             mem_ack,
    input logic             mem_write,
    input logic             mem_wvalid,
    input logic [     31:0] mem_addr,
    input logic             mem_strb[npu_pkg::BUS_BYTES],
    input logic [     31:0] seg_addr,      // 這一段的起點
    input logic [     31:0] window_base,   // 啟動時記下來的 DMA_BASE、DMA_LIMIT
    input logic [     31:0] window_limit,
    input logic             obuf_we[N],
    input logic             ibuf_we[npu_pkg::BUS_BYTES],
    input logic [npu_pkg::BUF_AW-1:0] dma_addr,
    input logic [CFG_W-1:0] cfg          // 層的設定，全部接在一起
);
  localparam logic [2:0] IDLE = 0, START = 1, RECORD = 2, INPUT = 3, COMPUTE = 4, OUTPUT = 5;
  default clocking @(posedge clk); endclocking
  default disable iff (!rst_n);

  start_makes_busy : assert property (start && ready |=> !ready && stage == START)
    else $error("start 之後的下一個週期應該是忙的，而且在第一段");

  done_one_cycle : assert property (done |=> !done && ready)
    else $error("done 應該只亮一個週期，下一個週期就閒下來");

  done_when_busy : assert property (done |-> !ready && stage == (refused ? START : OUTPUT))
    else $error("done 應該在寫輸出的最後一個週期；被 DMA 視窗擋下時在啟動的最後一個週期");

  refused_is_done : assert property (refused |-> done)
    else $error("擋下這一層的那個週期也是它的最後一個週期");

  start_takes_4 : assert property (stage != START ##1 stage == START |-> (stage == START)[*4] ##1 stage == ($past(refused) ? IDLE : RECORD))
    else $error("啟動應該剛好 4 個週期（C_START），接著讀層紀錄；被擋下就回到閒著");

  // 只能往下一段走，不能跳、不能回頭。寫成「每個週期 |=> 不變，或往下一段」而不是「$changed(stage) |-> …」：
  // disable iff 只取消「正在檢查的這一次」，後者在重置放開的那個週期會拿重置之前的 $past 來比，誤報。
  stages_in_order : assert property (1'b1 |=> $stable(stage) || stage == ($past(stage) == OUTPUT || $past(refused) ? IDLE : $past(stage) + 3'd1))
    else $error("五段的順序錯了：從第 %0d 段跳到第 %0d 段", $past(stage), stage);

  dma_only_in_its_stages : assert property (mem_req == (stage == RECORD || stage == INPUT || stage == OUTPUT))
    else $error("不在搬運的那三段，卻舉起了 mem_req（或該搬的時候沒有舉）");

  write_only_in_output : assert property (mem_req |-> mem_write == (stage == OUTPUT))
    else $error("只有寫輸出那一段可以往外部記憶體寫");

  // 檢查的是外面的記憶體：要寫的資料還沒從 SRAM 讀出來，就不能說收到了。
  ack_needs_data : assert property (mem_ack && mem_write |-> mem_wvalid)
    else $error("要寫出去的資料還沒準備好，外部記憶體就回了 mem_ack");

  config_is_stable : assert property (!ready || start |=> ready || $stable(cfg))
    else $error("這一層還沒做完，層的設定就變了");

  // DMA 視窗（規格 7.5）。不管前面怎麼檢查的，只看真的送上匯流排的每一個位元組。
  for (genvar i = 0; i < npu_pkg::BUS_BYTES; i++) begin : g_window
    byte_in_window : assert property (mem_req && mem_strb[i] |-> mem_addr + 32'(i) >= window_base && mem_addr + 32'(i) <= window_limit)
      else $error("DMA 要碰視窗外的位元組：%08x", mem_addr + 32'(i));
    never_wraps : assert property (mem_req && mem_strb[i] |-> mem_addr + 32'(i) >= seg_addr)
      else $error("DMA 的位址繞回 0 了：從 %08x 起的一段，碰到 %08x", seg_addr, mem_addr + 32'(i));
  end

  for (genvar i = 0; i < npu_pkg::BUS_BYTES; i++) begin : g_ibuf
    ibuf_written_aligned : assert property (ibuf_we[i] |-> dma_addr[2:0] == 0)
      else $error("寫 IBUF 的位址要是 8 的倍數，現在是 %0d（rtl/lane_buffer.sv 沒有看低 3 位元）", dma_addr);
  end

  for (genvar i = 0; i < N; i++) begin : g
    obuf_only_in_compute : assert property (obuf_we[i] |-> stage == COMPUTE)
      else $error("不在計算那一段，卻寫了 OBUF 的第 %0d 個位元組", i);
  end
endmodule
