// DMA：在外部記憶體和緩衝區之間搬一段連續的位元組（docs/npu-spec.md 第 9 節）。
//
// 和記憶體的交握：mem_req 從第一個週期起一直舉著；記憶體準備好的那個週期舉起 mem_ack，那個週期就搬 8 個位元組。
//
//   mem_req   ┌──────────────────────────────┐
//   mem_ack   ........(等 16 個週期)┌────────┘     n = 20：3 筆，最後一筆只有 4 個位元組有效
//   beat                             0  1  2
//
// 等幾個週期由記憶體決定，這裡只管一筆一筆數。往外寫的時候，資料要先從 SRAM 讀出來（read_ahead.sv），所以多一個 mem_wvalid：
// 它是 0 的週期，記憶體不能舉 mem_ack。照規格第 9 節先等 16 個週期的記憶體，永遠不會遇到。
// 位址可以從任何地方開始：這個玩具記憶體一次給「從 mem_addr 起的 8 個位元組」，
// 真的匯流排只給對齊的，沒對齊時會多一筆。
module dma #(
    localparam int unsigned BUS   = npu_pkg::BUS_BYTES,
    localparam int unsigned A_W   = npu_pkg::BUF_AW,
    localparam int unsigned LEN_W = npu_pkg::LEN_W
) (
    input  logic clk,
    input  logic rst_n,

    input  logic             run,     // 搬的期間一直是 1；last_beat 之後放下，或直接換下一段
    input  logic             write,   // 1：緩衝區 → 外部記憶體
    input  logic [     31:0] addr,
    input  logic [LEN_W-1:0] bytes,   // 至少 1
    input  logic [LEN_W-1:0] skip,    // 開頭幾個位元組搬了但不存（層紀錄的標頭）
    output logic             last_beat,

    output logic             mem_req,
    output logic             mem_write,
    output logic [     31:0] mem_addr,
    output logic [LEN_W-1:0] mem_bytes,   // 這一段總共幾個位元組
    output logic             mem_strb[BUS],  // 這一筆的第幾個位元組有效
    input  logic             mem_ack,

    output logic [  A_W-1:0] buf_addr,    // 緩衝區裡的位置（第一個有效位元組 = 0）
    output logic             buf_we[BUS]
);
  logic [LEN_W-1:0] at;  // 已經搬了幾個位元組：0、8、16…
  assign last_beat = run && mem_ack && (LEN_W + 1)'(at) + (LEN_W + 1)'(BUS) >= (LEN_W + 1)'(bytes);

  always_ff @(posedge clk) begin
    if (!rst_n || !run || last_beat) at <= '0;
    else if (mem_ack) at <= at + LEN_W'(BUS);
  end

  assign mem_req   = run;
  assign mem_write = write;
  assign mem_addr  = addr + 32'(at);
  assign mem_bytes = bytes;
  assign buf_addr  = A_W'(at) - A_W'(skip);
  for (genvar i = 0; i < BUS; i++) begin : g_byte
    logic [LEN_W:0] pos;
    assign pos         = (LEN_W + 1)'(at) + (LEN_W + 1)'(i);
    assign mem_strb[i] = run && pos < (LEN_W + 1)'(bytes);
    assign buf_we[i]   = mem_strb[i] && !write && mem_ack && pos >= (LEN_W + 1)'(skip);
  end
endmodule
