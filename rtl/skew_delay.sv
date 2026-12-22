// 斜切延遲線（skew）：N 列資料一起進來，第 r 列晚 r 個週期出去。
//
// MAC 陣列（Step 22）的輸入側要它：第 p 個向量的第 r 個元素要在週期 s + p + r 進第 r 列（docs/npu-spec.md 4.1）。
// 同一件事在架構模型裡是一行減法（src/npu/mac_array.cpp：p = (t − s) − r）；硬體沒有「第幾個週期」可以查，
// 只能讓資料真的在正反器裡多待 r 個週期。
module skew_delay #(
    parameter int unsigned N = npu_pkg::ARRAY_N,
    parameter int unsigned W = npu_pkg::XOFF_W
) (
    input  logic                clk,
    input  logic                rst_n,  // 同步重置，低電位有效：上升緣看到 0 就把整條線清成 0
    input  logic signed [W-1:0] d[N],   // d[r]：第 r 列這個週期進來的值
    output logic signed [W-1:0] q[N]    // q[r]：第 r 列 r 個週期之前進來的值
);
  // 第 0 列不延遲：就是一條線。
  assign q[0] = d[0];

  // generate 的 for 不是執行時的迴圈：它在產生電路時展開，複製出 N − 1 份不一樣長的延遲線。
  for (genvar r = 1; r < N; r++) begin : g_row
    // 第 r 列有 r 個正反器排成一串（移位暫存器）。
    logic signed [W-1:0] stage[r];

    // always_ff @(posedge clk)：這一塊只在時脈的上升緣動作，stage 會變成真的正反器。
    always_ff @(posedge clk) begin
      if (!rst_n) begin
        for (int i = 0; i < r; i++) stage[i] <= '0;
      end else begin
        stage[0] <= d[r];
        // <=（非阻塞指定）：右邊全部先用上升緣之前的舊值算好，再一起換上。
        // 寫成 = 的話，stage[1] 會讀到剛剛才寫進 stage[0] 的新值，資料一個週期就衝到底。
        // 這和架構模型的「先算 new、再一起換上」（決策 D47）是同一件事。
        for (int i = 1; i < r; i++) stage[i] <= stage[i-1];
      end
    end

    assign q[r] = stage[r-1];
  end
endmodule
