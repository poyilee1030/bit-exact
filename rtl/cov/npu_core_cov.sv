// NPU 的功能覆蓋率：規格說會發生的情況，隨機的層有沒有都碰到（只在 -DBITEXACT_RTL_COVERAGE=ON 時編進去）。
//
//   covergroup   一組要一起看的情況；sample() 一次，每個 coverpoint 依當時的值，把對應的格子（bin）加 1
//   coverpoint   看一個值；bins 名字 = {…} 是「值落在這裡面算一次」；bins t = (a => b) 是「上一次 a、這一次 b」
//   cross        兩個以上 coverpoint 的組合，格子數相乘
//
// 名字不要取 start、stop、sample：covergroup 自己有這幾個方法，Verilator 5.054 會安靜地量到錯的東西。
module npu_core_cov #(
    parameter  int unsigned N    = npu_pkg::ARRAY_N,
    localparam int unsigned K_W  = npu_pkg::K_W,
    localparam int unsigned M_W  = npu_pkg::M_W,
    localparam int unsigned P_W  = npu_pkg::P_W,
    localparam int unsigned CO_W = npu_pkg::COORD_W
) (
    input logic                              clk,
    input logic                              rst_n,
    input logic                              start,
    input logic                              ready,
    input logic                              done,
    input logic                              overflow,
    input logic                              refused,
    input logic                              use_ppu,
    input logic                              average,
    input logic        [            M_W-1:0] groups,
    input logic        [            P_W-1:0] dim_p,
    input logic        [            K_W-1:0] dim_k,
    input logic        [            M_W-1:0] dim_m,
    input logic        [npu_pkg::BUF_AW-1:0] out_channels,
    input logic signed [           CO_W-1:0] first_iy,
    input logic signed [           CO_W-1:0] first_ix,
    input logic        [ npu_pkg::LEN_W-1:0] in_bytes,
    input logic        [ npu_pkg::LEN_W-1:0] out_bytes,
    input logic                              mem_req,
    input logic                              mem_ack,
    input logic                              last_beat,
    input logic        [                2:0] stage
);
  // 先把要看的東西算成小的數，格子才寫得清楚。
  logic [2:0] k_rem, m_rem, c_rem, in_rem, out_rem;
  logic depthwise, k_one, m_one, p_one, top, left;
  assign k_rem     = 3'(32'(dim_k) % N);
  assign m_rem     = 3'(32'(dim_m) % N);
  assign c_rem     = 3'(32'(out_channels) % N);
  assign in_rem    = 3'(32'(in_bytes) % npu_pkg::BUS_BYTES);
  assign out_rem   = 3'(32'(out_bytes) % npu_pkg::BUS_BYTES);
  assign depthwise = groups > 1;
  assign k_one     = 32'(dim_k) <= N;  // 只有一塊 K
  assign m_one     = 32'(dim_m) <= N;  // 只有一塊 M
  assign p_one     = dim_p == 1;       // 只有一個輸出位置：全連接，或濾波器和圖一樣大
  assign top       = first_iy < 0;     // 窗口伸出圖的上面
  assign left      = first_ix < 0;

  // 有乘加的層：conv2d、全連接是一次矩陣乘法，depthwise 每個通道一次。
  covergroup mac_layer;
    kind: coverpoint depthwise {bins one_gemm = {0}; bins per_channel = {1};}
    k: coverpoint k_rem;            // 最後一塊 K 剩幾列（0：剛好滿）
    m: coverpoint m_rem;            // 最後一塊 M 剩幾行
    k_blocks: coverpoint k_one {bins several = {0}; bins single = {1};}
    m_blocks: coverpoint m_one {bins several = {0}; bins single = {1};}
    positions: coverpoint p_one {bins several = {0}; bins single = {1};}
    pad_top: coverpoint top {bins no = {0}; bins yes = {1};}
    pad_left: coverpoint left {bins no = {0}; bins yes = {1};}
    k_m: cross k, m;                // 最後一塊的形狀：8 × 8 種
    blocks: cross kind, k_blocks, m_blocks;
    pad: cross kind, pad_top, pad_left;
  endgroup

  // 池化與 ReLU。
  covergroup ppu_layer;
    mode: coverpoint average {bins largest = {0}; bins mean = {1};}
    channels: coverpoint c_rem;     // 最後一組通道剩幾個
    pad_top: coverpoint top {bins no = {0}; bins yes = {1};}
    pad_left: coverpoint left {bins no = {0}; bins yes = {1};}
    mode_channels: cross mode, channels;
    pad: cross mode, pad_top, pad_left;
  endgroup

  // 每一層都有的：最後一筆搬運剩幾個位元組；上一層與這一層的種類（上一層留下的狀態會不會影響這一層）。
  covergroup every_layer;
    in_tail: coverpoint in_rem;
    out_tail: coverpoint out_rem;
    unit: coverpoint use_ppu {
      bins mac_then_mac = (0 => 0);
      bins mac_then_ppu = (0 => 1);
      bins ppu_then_mac = (1 => 0);
      bins ppu_then_ppu = (1 => 1);
    }
  endgroup

  // 取樣的時刻：Verilator 5.054 在上升緣呼叫 sample() 時，讀到的可能是「更新之後」的正反器（在哪一段被重置，
  // 全部變成「閒著」）。所以上升緣先把這個週期的值記下來，等下降緣、大家都穩定了再取樣。
  logic accepted, finished, was_reset, over_q, refused_q, gap, moved;
  logic [2:0] stage_q, stage_seq;
  always_ff @(posedge clk) begin
    accepted  <= rst_n && start && ready;
    finished  <= rst_n && done;
    was_reset <= !rst_n;
    over_q    <= overflow;
    refused_q <= refused;
    stage_q   <= stage;
    stage_seq <= rst_n ? stage : 3'd7;  // 重置打斷的不算轉換（從寫輸出被重置成閒著，不是「做完」）
    gap       <= mem_req && !mem_ack && moved;  // 已經搬了幾筆，記憶體又停一下
    moved     <= rst_n && mem_req && !last_beat && (moved || mem_ack);  // 換下一次搬運：重新算
  end

  covergroup at_done;
    over: coverpoint over_q {bins fits = {0}; bins overflowed = {1};}
    window: coverpoint refused_q {bins ran = {0}; bins stopped = {1};}
  endgroup

  // 每個週期：五段的轉換、記憶體搬到一半停一下；在哪一段被重置。
  covergroup every_cycle;
    stages: coverpoint stage_seq {
      bins start_layer = (0 => 1);
      bins read_record = (1 => 2);
      bins read_input = (2 => 3);
      bins compute = (3 => 4);
      bins write_output = (4 => 5);
      bins finish = (5 => 0);
      bins give_up = (1 => 0);  // 被 DMA 視窗擋下
    }
    slow_memory: coverpoint gap {bins steady = {0}; bins paused = {1};}
  endgroup
  covergroup on_reset;
    where_reset: coverpoint stage_q {
      bins idle = {0};
      bins starting = {1};
      bins reading_record = {2};
      bins reading_input = {3};
      bins computing = {4};
      bins writing_output = {5};
    }
  endgroup

  mac_layer   cg_mac   = new;
  ppu_layer   cg_ppu   = new;
  every_layer cg_layer = new;
  at_done     cg_done  = new;
  every_cycle cg_cycle = new;
  on_reset    cg_reset = new;
  always @(negedge clk) begin
    cg_cycle.sample();
    if (was_reset) begin
      cg_reset.sample();
    end else begin
      if (accepted) begin
        cg_layer.sample();
        if (use_ppu) cg_ppu.sample();
        else cg_mac.sample();
      end
      if (finished) cg_done.sample();
    end
  end
endmodule
