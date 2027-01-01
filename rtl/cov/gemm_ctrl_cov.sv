// 矩陣乘法的狀態機：每一種轉換都走過嗎（covergroup 的說明見 rtl/cov/npu_core_cov.sv）。
module gemm_ctrl_cov (
    input logic       clk,
    input logic       rst_n,
    input logic [2:0] state
);
  localparam logic [2:0] IDLE = 0, LOAD = 1, STREAM = 2, DRAIN = 3, REQUANT = 4, FLUSH = 5;
  // 重置記成 7：在 FLUSH 被重置成 IDLE，不算「做完」的那種轉換。
  logic [2:0] seen;
  always_ff @(posedge clk) seen <= rst_n ? state : 3'd7;
  covergroup control;
    transitions: coverpoint seen {
      bins idle_load = (IDLE => LOAD);
      bins load_stream = (LOAD => STREAM);
      bins stream_drain = (STREAM => DRAIN);
      bins drain_load = (DRAIN => LOAD);        // 還有下一塊 K
      bins drain_requant = (DRAIN => REQUANT);  // K 做完了
      bins requant_flush = (REQUANT => FLUSH);  // 等最後一個值走完再量化的管線
      bins flush_load = (FLUSH => LOAD);        // 下一塊 M，或 depthwise 的下一個通道
      bins flush_idle = (FLUSH => IDLE);
    }
  endgroup
  control cg = new;
  always @(negedge clk) cg.sample();  // 為什麼是下降緣：見 npu_core_cov.sv
endmodule
