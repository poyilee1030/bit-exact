// 一個 PE（processing element）：一次乘加，三個暫存器（docs/npu-spec.md 4.1）。
//
//            psum_in（上面的 PE 上一個週期算的）
//                 │
//   x_in ──▶  mac = psum_in + w × x_in  ──▶ x_out（下一個週期給右邊）
//                 │
//            psum_out（下一個週期給下面）
//
// 權重載進來之後不動（weight-stationary），動的是輸入和部分和。
module pe #(
    parameter int unsigned PSUM_W = 19  // 部分和的寬度，由 mac_array 依 N 算好傳進來
) (
    input  logic                              clk,
    input  logic                              rst_n,     // 同步重置，低電位有效
    input  logic                              load,      // 這個週期結束時把 w_in 存進權重暫存器
    input  logic signed [npu_pkg::INT8_W-1:0] w_in,
    input  logic signed [npu_pkg::XOFF_W-1:0] x_in,
    input  logic signed [         PSUM_W-1:0] psum_in,
    output logic signed [npu_pkg::XOFF_W-1:0] x_out,
    output logic signed [         PSUM_W-1:0] mac,       // 這個週期的結果（還沒進暫存器）
    output logic signed [         PSUM_W-1:0] psum_out   // 上一個週期的結果
);
  logic signed [npu_pkg::INT8_W-1:0] w;

  // 乘法兩邊先延伸到 PSUM_W 位元，積和部分和才會一樣寬。寬度夠不夠由 mac_array 保證。
  assign mac = psum_in + PSUM_W'(w) * PSUM_W'(x_in);

  always_ff @(posedge clk) begin
    if (!rst_n) begin
      w        <= '0;
      x_out    <= '0;
      psum_out <= '0;
    end else begin
      if (load) w <= w_in;  // 沒有 else：load 是 0 時 w 保持原來的值，這就是正反器的「記住」
      x_out    <= x_in;
      psum_out <= mac;
    end
  end
endmodule
