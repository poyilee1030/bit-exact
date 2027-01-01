// NPU 的最上層：DMA、三塊緩衝區、矩陣乘法與後處理單元（docs/npu-spec.md 第 1、9 節）。
//
//   外部記憶體 ─▶ dma ─▶ WBUF ─┐
//                    └▶ IBUF ─┼─▶ npu_compute 或 ppu ─▶ OBUF ─▶ dma ─▶ 外部記憶體
//
// 一層依序走：啟動 4 個週期 → 搬層紀錄 → 搬輸入 → 計算 → 搬輸出。彼此不重疊，中間不空週期。
// 啟動的 4 個週期同時檢查 DMA 視窗，一個週期一段；有一段伸出去就到此為止，外部記憶體一次都沒有要求過（規格 7.5）。
// 層紀錄不在這裡解析：設定由 C++ 換算好送進來（Step 26 由 NPU 裝置做）；整層要放得進緩衝區。
module npu_core #(
    parameter  int unsigned N     = npu_pkg::ARRAY_N,
    localparam int unsigned BUS   = npu_pkg::BUS_BYTES,
    localparam int unsigned A_W   = npu_pkg::BUF_AW,
    localparam int unsigned D_W   = npu_pkg::DIM_W,
    localparam int unsigned K_W   = npu_pkg::K_W,
    localparam int unsigned M_W   = npu_pkg::M_W,
    localparam int unsigned P_W   = npu_pkg::P_W,
    localparam int unsigned CO_W  = npu_pkg::COORD_W,
    localparam int unsigned LEN_W = npu_pkg::LEN_W,
    localparam int unsigned SPAN_W = npu_pkg::SPAN_W
) (
    input  logic clk,
    input  logic rst_n,
    input  logic start,     // ready = 1 時看到 1，下一個週期就是這一層的週期 0
    output logic ready,
    output logic done,      // 最後一個週期
    output logic overflow,  // done 時：這一層有累加值超出 int32
    output logic refused,   // done 時：有一段在 DMA 視窗外，這一層沒有做

    // 層的設定（include/bitexact/npu/layer_config.h 換算）；忙的時候不能變（位址與長度例外：start 的時候就記下來了）
    input logic                   use_ppu,       // 池化、ReLU
    input logic                   average,
    input logic        [ D_W-1:0] filter_h,
    input logic        [ D_W-1:0] out_h,
    input logic        [    31:0] record_addr,
    input logic        [    31:0] in_addr,
    input logic        [    31:0] out_addr,
    input logic        [LEN_W-1:0] record_bytes,  // 整筆層紀錄，8 + B
    input logic        [LEN_W-1:0] header_bytes,  // 其中參數之前的部分：搬了但不存
    input logic        [LEN_W-1:0] in_bytes,      // 要搬的：只有用得到的列
    input logic        [SPAN_W-1:0] in_whole,     // 整個輸入張量；視窗檢查的是它（規格 7.2）
    input logic        [LEN_W-1:0] out_bytes,
    input logic        [ P_W-1:0] dim_p,        // OH × OW
    input logic        [ K_W-1:0] dim_k,
    input logic        [ M_W-1:0] dim_m,
    input logic        [ M_W-1:0] groups,       // 幾次矩陣乘法：depthwise 是 C_in，其他是 1
    input logic        [ D_W-1:0] in_h,
    input logic        [ D_W-1:0] in_w,
    input logic        [ D_W-1:0] out_w,
    input logic        [ K_W-1:0] filter_w,
    input logic        [ K_W-1:0] filter_c,
    input logic        [ K_W-1:0] stride_h,
    input logic        [ K_W-1:0] stride_w,
    input logic signed [CO_W-1:0] first_iy,
    input logic signed [CO_W-1:0] first_ix,
    input logic        [ A_W-1:0] first_org,
    input logic        [ A_W-1:0] pixel_step,
    input logic        [ A_W-1:0] row_step,
    input logic        [ A_W-1:0] org_dx,
    input logic        [ A_W-1:0] org_dy,
    input logic        [ A_W-1:0] weights_at,   // 權重在 WBUF 的哪裡開始（前面是每個通道 12 位元組的 m、s、bias）
    input logic        [ A_W-1:0] weight_dk,    // k 加 1，權重的位址加多少
    input logic        [ A_W-1:0] weight_dm,    // m 加 1，權重的位址加多少
    input logic        [ A_W-1:0] out_channels, // OBUF 裡相鄰兩個輸出位置差幾個位元組 = C_out
    input logic signed [     7:0] in_zp,
    input logic signed [     7:0] out_zp,
    input logic signed [     7:0] act_min,
    input logic signed [     7:0] act_max,

    // DMA 視窗：DMA_BASE、DMA_LIMIT 暫存器的值，兩端都算在內
    input logic        [    31:0] dma_base,
    input logic        [    31:0] dma_limit,

    // 外部記憶體（rtl/dma.sv）
    output logic             mem_req,
    output logic             mem_write,
    output logic [     31:0] mem_addr,
    output logic [LEN_W-1:0] mem_bytes,
    output logic             mem_strb[BUS],
    output logic [      7:0] mem_wdata[BUS],
    output logic             mem_wvalid,  // 往外寫：mem_wdata 準備好了；0 的時候不能舉 mem_ack
    input  logic             mem_ack,
    input  logic [      7:0] mem_rdata[BUS],

    // 給測試看：現在在哪一段；這個週期送進再量化的累加值，與它的 int8 會寫到 OBUF 的哪裡
    output logic        [               2:0] stage,
    output logic                             acc_valid[N],
    output logic        [           A_W-1:0] acc_addr,
    output logic signed [npu_pkg::ACC_W-1:0] acc[N]
);
  // ---- 一層的五段 ----
  typedef enum logic [2:0] {IDLE, START, RECORD, INPUT, COMPUTE, OUTPUT} stage_t;
  stage_t state, next;
  logic [1:0] start_cnt;  // 啟動的固定成本 C_START = 4；也是正在檢查第幾段
  logic last_beat, compute_done;
  assign stage = state;
  assign done  = (state == OUTPUT && last_beat) || refused;
  assign ready = state == IDLE;
  always_comb begin
    next = state;
    case (state)
      IDLE:    if (start) next = START;
      START:   if (start_cnt == 2'd3) next = refused ? IDLE : RECORD;
      RECORD:  if (last_beat) next = INPUT;
      INPUT:   if (last_beat) next = COMPUTE;
      COMPUTE: if (compute_done) next = OUTPUT;
      OUTPUT:  if (last_beat) next = IDLE;
      default: next = IDLE;
    endcase
  end
  always_ff @(posedge clk) begin
    if (!rst_n) begin
      state     <= IDLE;
      start_cnt <= '0;
    end else begin
      state     <= next;
      start_cnt <= state == START ? start_cnt + 1'b1 : '0;
    end
  end

  // ---- 啟動時記下來：之後檢查的和搬的都是這一份。外面在檢查完之後才換掉接腳，也騙不過電路 ----
  logic [31:0] record_from, in_from, out_from, window_base, window_limit;
  logic [LEN_W-1:0] record_len, in_len, out_len;
  logic [SPAN_W-1:0] in_span;
  always_ff @(posedge clk) begin
    if (ready && start) begin
      record_from  <= record_addr;
      record_len   <= record_bytes;
      in_from      <= in_addr;
      in_len       <= in_bytes;
      in_span      <= in_whole;
      out_from     <= out_addr;
      out_len      <= out_bytes;
      window_base  <= dma_base;
      window_limit <= dma_limit;
    end
  end

  // ---- DMA 視窗：4 個週期看 4 段，前 3 次的結果記在 outside，第 4 次當場決定 ----
  logic [31:0] check_addr;
  logic [SPAN_W-1:0] check_bytes;
  logic inside_window, outside;
  always_comb begin
    case (start_cnt)
      2'd0: begin
        check_addr  = record_from;
        check_bytes = SPAN_W'(record_len);
      end
      2'd1: begin
        check_addr  = in_from;
        check_bytes = SPAN_W'(in_len);  // 真的要搬的。in_whole 不會比它小，但是擋不擋得住不靠這個前提
      end
      2'd2: begin
        check_addr  = in_from;
        check_bytes = in_span;
      end
      default: begin
        check_addr  = out_from;
        check_bytes = SPAN_W'(out_len);
      end
    endcase
  end
  dma_window u_window (
      .base(window_base), .limit(window_limit), .addr(check_addr), .bytes(check_bytes), .ok(inside_window));
  always_ff @(posedge clk) outside <= state == START && (outside || !inside_window);
  assign refused = state == START && start_cnt == 2'd3 && (outside || !inside_window);

  // ---- DMA：三段共用一個 ----
  logic [A_W-1:0] dma_addr;
  logic dma_we[BUS];
  logic [31:0] seg_addr;
  logic [LEN_W-1:0] seg_bytes, seg_skip;
  always_comb begin
    seg_skip = '0;
    case (state)
      RECORD: begin
        seg_addr  = record_from;
        seg_bytes = record_len;
        seg_skip  = header_bytes;
      end
      INPUT: begin
        seg_addr  = in_from;
        seg_bytes = in_len;
      end
      default: begin
        seg_addr  = out_from;
        seg_bytes = out_len;
      end
    endcase
  end
  dma u_dma (
      .clk, .rst_n, .run(state == RECORD || state == INPUT || state == OUTPUT), .write(state == OUTPUT),
      .addr(seg_addr), .bytes(seg_bytes), .skip(seg_skip), .last_beat,
      .mem_req, .mem_write, .mem_addr, .mem_bytes, .mem_strb, .mem_ack, .buf_addr(dma_addr), .buf_we(dma_we)
  );

  // ---- 緩衝區：都是 SRAM，這個週期給位址，下一個週期值才出來 ----
  logic ibuf_we[BUS], wbuf_we[BUS], obuf_we[N], weight_en, param_en, out_rd_en;
  logic [A_W-1:0] ibuf_addr[N], weight_addr, param_addr, obuf_addr, out_rd_addr;
  logic [7:0] ibuf_out[N], ibuf_data[N], weight_data[N], param_data[12], obuf_data[N], out_rd_data[BUS];
  for (genvar i = 0; i < BUS; i++) begin : g_bus
    assign ibuf_we[i] = dma_we[i] && state == INPUT;
    assign wbuf_we[i] = dma_we[i] && state == RECORD;
  end
  lane_buffer #(.N(N)) u_ibuf (
      .clk, .we(ibuf_we), .wr_addr(dma_addr), .wr_data(mem_rdata), .rd_addr(ibuf_addr), .rd_data(ibuf_out));
  always_ff @(posedge clk) ibuf_data <= ibuf_out;  // SRAM 的值只停一個週期；乘加與池化共用這一排正反器
  line_buffer #(.WR(BUS), .RD0(12), .RD1(N)) u_wbuf (
      .clk, .we(wbuf_we), .wr_addr(dma_addr), .wr_data(mem_rdata),
      .rd0_en(param_en), .rd0_addr(param_addr), .rd0_data(param_data),
      .rd1_en(weight_en), .rd1_addr(weight_addr), .rd1_data(weight_data));
  /* verilator lint_off PINCONNECTEMPTY */
  line_buffer #(.WR(N), .RD1(BUS)) u_obuf (
      .clk, .we(obuf_we), .wr_addr(obuf_addr), .wr_data(obuf_data),
      .rd0_en(1'b0), .rd0_addr('0), .rd0_data(),
      .rd1_en(out_rd_en), .rd1_addr(out_rd_addr), .rd1_data(out_rd_data));
  /* verilator lint_on PINCONNECTEMPTY */
  read_ahead u_ahead (
      .clk, .rst_n, .run(state == OUTPUT), .pop(mem_ack && state == OUTPUT), .valid(mem_wvalid), .data(mem_wdata),
      .rd_en(out_rd_en), .rd_addr(out_rd_addr), .rd_data(out_rd_data));

  // ---- 計算：兩個單元，一層只用其中一個。最後一筆輸入搬完的下一個週期就開始 ----
  /* verilator lint_off PINCONNECTEMPTY */
  logic go, mac_done, ppu_done, mac_over;
  assign go           = state == INPUT && last_beat;
  assign compute_done = use_ppu ? ppu_done : mac_done;
  assign overflow     = mac_over && !use_ppu && !refused;  // 沒有做的那一層，mac_over 還是上一層的

  logic [A_W-1:0] mac_ibuf_addr[N], ppu_ibuf_addr[N], mac_obuf_addr, ppu_obuf_addr;
  logic [7:0] mac_obuf_data[N], ppu_obuf_data[N];
  logic mac_obuf_we[N], ppu_obuf_we[N];
  npu_compute #(.N(N)) u_compute (
      .start(go && !use_ppu), .ready(), .done(mac_done), .overflow(mac_over),
      .ibuf_addr(mac_ibuf_addr), .obuf_we(mac_obuf_we), .obuf_addr(mac_obuf_addr), .obuf_data(mac_obuf_data), .*
  );
  ppu #(.N(N)) u_ppu (
      .start(go && use_ppu), .ready(), .done(ppu_done), .channels(M_W'(out_channels)),
      .ibuf_addr(ppu_ibuf_addr), .obuf_we(ppu_obuf_we), .obuf_addr(ppu_obuf_addr), .obuf_data(ppu_obuf_data), .*
  );
  assign ibuf_addr = use_ppu ? ppu_ibuf_addr : mac_ibuf_addr;
  assign obuf_addr = use_ppu ? ppu_obuf_addr : mac_obuf_addr;
  assign obuf_data = use_ppu ? ppu_obuf_data : mac_obuf_data;
  assign obuf_we   = use_ppu ? ppu_obuf_we : mac_obuf_we;
endmodule
