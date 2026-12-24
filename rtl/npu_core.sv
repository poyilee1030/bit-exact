// NPU 的資料通路：三塊緩衝區，加上卷積、depthwise、全連接的計算（docs/npu-spec.md 第 1 節）。
//
// 這一章的緩衝區由外面直接寫、直接讀；Step 25 換成 DMA，並加上池化與 ReLU。
module npu_core #(
    parameter  int unsigned N    = npu_pkg::ARRAY_N,
    localparam int unsigned BUS  = npu_pkg::BUS_BYTES,
    localparam int unsigned A_W  = npu_pkg::BUF_AW,
    localparam int unsigned D_W  = npu_pkg::DIM_W,
    localparam int unsigned K_W  = npu_pkg::K_W,
    localparam int unsigned M_W  = npu_pkg::M_W,
    localparam int unsigned P_W  = npu_pkg::P_W,
    localparam int unsigned CO_W = npu_pkg::COORD_W
) (
    input  logic clk,
    input  logic rst_n,
    input  logic start,
    output logic ready,
    output logic done,
    output logic overflow,

    // 層的設定（include/bitexact/npu/layer_config.h 換算）；忙的時候不能變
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

    // 寫 IBUF、WBUF，讀 OBUF：一次 BUS 個相鄰的位元組
    input  logic           ibuf_we[BUS],
    input  logic           wbuf_we[BUS],
    input  logic [A_W-1:0] load_addr,
    input  logic [    7:0] load_data[BUS],
    input  logic [A_W-1:0] out_addr,
    output logic [    7:0] out_data[BUS],

    // 給測試看：這個週期寫進 OBUF 的位址，與再量化之前的累加值
    output logic                             obuf_we[N],
    output logic        [           A_W-1:0] obuf_addr,
    output logic signed [npu_pkg::ACC_W-1:0] acc[N]
);
  logic [A_W-1:0] ibuf_addr[N], wbuf_addr[N+12];
  logic [7:0] ibuf_data[N], wbuf_data[N+12], obuf_data[N];

  byte_buffer #(.RD(N), .WR(BUS)) u_ibuf (
      .clk, .we(ibuf_we), .wr_addr(load_addr), .wr_data(load_data), .rd_addr(ibuf_addr), .rd_data(ibuf_data));
  byte_buffer #(.RD(N + 12), .WR(BUS)) u_wbuf (
      .clk, .we(wbuf_we), .wr_addr(load_addr), .wr_data(load_data), .rd_addr(wbuf_addr), .rd_data(wbuf_data));

  npu_compute #(.N(N)) u_compute (.*);

  logic [A_W-1:0] obuf_rd_addr[BUS];
  for (genvar i = 0; i < BUS; i++) begin : g_rd
    assign obuf_rd_addr[i] = out_addr + A_W'(i);
  end
  byte_buffer #(.RD(BUS), .WR(N)) u_obuf (
      .clk, .we(obuf_we), .wr_addr(obuf_addr), .wr_data(obuf_data), .rd_addr(obuf_rd_addr), .rd_data(out_data));
endmodule
