// DMA 視窗的檢查（docs/npu-spec.md 第 7.5 節）：從 addr 起的 bytes 個位元組，是不是都在 base 到 limit 之間（兩端都算）。
//
//            base                      limit
//   ──────────┼──────────────────────────┼──────────
//                  addr ├────────┤ last               ok = 1
//        addr ├────────┤ last                         ok = 0：頭伸出去
//                                  addr ├────────┤    ok = 0：尾伸出去
//
// 純組合邏輯，一個加法、兩個比較。last 多留 1 個位元：32 位元加到繞回 0 的話，尾巴會變成很小的數，看起來像在視窗裡。
module dma_window (
    input  logic [                31:0] base,
    input  logic [                31:0] limit,
    input  logic [                31:0] addr,
    input  logic [npu_pkg::SPAN_W-1:0] bytes,  // 至少 1
    output logic                        ok
);
  logic [32:0] last;
  assign last = {1'b0, addr} + 33'(bytes) - 33'd1;
  assign ok   = addr >= base && last <= {1'b0, limit};
endmodule
