// rtl/gemm_ctrl.sv 的斷言：每個狀態停留幾個週期（docs/npu-spec.md 4.1、4.2）。讀法見 rtl/sva/dma_sva.sv 的開頭。
module gemm_ctrl_sva #(
    parameter int unsigned N   = npu_pkg::ARRAY_N,
    parameter int unsigned P_W = npu_pkg::P_W
) (
    input logic           clk,
    input logic           rst_n,
    input logic           start,
    input logic           ready,
    input logic           done,
    input logic [P_W-1:0] dim_p,
    input logic           loading,
    input logic           streaming,
    input logic           lead,
    input logic           requant,
    input logic [P_W-1:0] cnt
);
  default clocking @(posedge clk); endclocking
  default disable iff (!rst_n);

  start_loads : assert property (start && ready |=> loading && cnt == 0)
    else $error("start 之後的下一個週期應該開始載入第 0 列權重");

  // a ##1 b：a 成立，而且下一個週期 b 成立；a[*N]：a 連續成立 N 個週期。
  // 開頭寫「!loading ##1 loading」而不用 $rose(loading)：重置放開的那個週期才不會拿重置之前的值來比。
  load_n_cycles : assert property (!loading ##1 loading |-> loading[*N] ##1 !loading && streaming)
    else $error("載入權重應該剛好 N 個週期，接著就送輸入");

  // dim_p 也要放進 $past：最後一個週期的下一個週期，外面可能已經換成下一次的 P。
  stream_p_cycles : assert property (streaming |=> streaming || $past(cnt == dim_p - 1'b1))
    else $error("送輸入應該剛好 P 個週期");
  stream_not_longer : assert property (streaming && cnt == dim_p - 1'b1 |=> !streaming)
    else $error("送完 P 個輸入向量還在送");

  // 第 0 列早一個週期讀輸入：讀了下一個週期就要送，要送的上一個週期就要讀。
  lead_then_stream : assert property (lead |=> streaming)
    else $error("第 0 列讀了輸入，下一個週期卻沒有送");
  stream_after_lead : assert property (streaming |-> $past(lead))
    else $error("送輸入的上一個週期，第 0 列沒有讀");

  // 最後一個輸入向量送進去之後，斜著走完陣列還要 2N − 2 個週期。
  drain_cycles : assert property (streaming ##1 !streaming |-> (!loading && !streaming && !requant)[*2*N-2] ##1 loading || requant)
    else $error("排空應該剛好 2N − 2 個週期");

  requant_p_cycles : assert property (requant |=> requant || $past(cnt == dim_p - 1'b1))
    else $error("再量化應該剛好 P 個週期");
  requant_not_longer : assert property (requant && cnt == dim_p - 1'b1 |=> !requant)
    else $error("送完 P 個位置還在再量化");

  // 最後一個位置送進再量化之後，還要 RD_STAGES + RQ_STAGES 個週期才走得完管線（先讀累加器，再算）；然後是下一塊，或做完（ready，但不是 done 的那個週期）。
  flush_cycles : assert property (requant ##1 !requant
                                  |-> (!loading && !streaming && !requant)[*npu_pkg::RD_STAGES+npu_pkg::RQ_STAGES] ##1 loading || ready && !done)
    else $error("等管線走完應該剛好 RD_STAGES + RQ_STAGES 個週期");

  one_thing_at_a_time : assert property ($onehot0({loading, streaming, requant}))
    else $error("載入、送輸入、再量化同時發生了兩件以上");

  done_is_last_write : assert property (done |-> $past(requant && cnt == dim_p - 1'b1, npu_pkg::RD_STAGES + npu_pkg::RQ_STAGES))
    else $error("done 應該只在最後一個位置走完管線、寫出去的那個週期");
endmodule
