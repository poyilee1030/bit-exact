// rtl/dma.sv 的斷言：請求在被接受之前不能變（docs/npu-spec.md 第 9 節、決策 D108）。
//
// 斷言是「每個週期都要成立的一句話」，一違規就在那個週期叫。這個檔案只看，不驅動任何訊號；
// 用 bind 掛到 dma 上（rtl/sva/bind_npu.sv），dma.sv 本身一個字都不用改。
//   a |-> b    同一個週期：a 成立時 b 也要成立
//   a |=> b    下一個週期：a 成立的下一個週期 b 要成立
//   $stable(x) 和上一個週期相同
module dma_sva #(
    localparam int unsigned LEN_W = npu_pkg::LEN_W
) (
    input logic             clk,
    input logic             rst_n,
    input logic             write,
    input logic             last_beat,
    input logic             mem_req,
    input logic             mem_ack,
    input logic             mem_write,
    input logic [     31:0] mem_addr,
    input logic [LEN_W-1:0] mem_bytes,
    input logic             buf_we[npu_pkg::BUS_BYTES]
);
  default clocking @(posedge clk); endclocking
  default disable iff (!rst_n);

  hold_until_ack : assert property (mem_req && !mem_ack |=> mem_req && $stable(mem_addr) && $stable(mem_bytes) && $stable(mem_write))
    else $error("DMA 的請求還沒被接受，位址、長度或方向就變了（或放下了請求）");

  next_beat : assert property (mem_req && mem_ack && !last_beat |=> mem_req && mem_addr == $past(mem_addr) + 32'd8 && $stable(mem_bytes))
    else $error("DMA 搬完一筆，下一筆的位址應該加 8");

  // 這一條檢查的是外面的記憶體，不是 dma：約定要兩邊都守。
  ack_needs_req : assert property (mem_ack |-> mem_req)
    else $error("沒有人要求，外部記憶體卻回了 mem_ack");

  for (genvar i = 0; i < npu_pkg::BUS_BYTES; i++) begin : g_we
    write_buffer_only_on_ack : assert property (buf_we[i] |-> mem_ack && !write)
      else $error("DMA 沒有收到資料（或正在往外寫），卻寫了緩衝區");
  end
endmodule
