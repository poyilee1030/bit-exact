// 再量化單元：int32 的累加值 → int8（docs/quant-spec.md 第 3 節，雙次捨入）。
//
//   左移並夾值 ─▶ shifted ─▶ 乘 ─▶ product ─▶ 捨入到高位 ─▶ high ─▶ 右移並捨入 ─▶ scaled ─▶ 加 zero point、夾值 ─▶ result
//                 正反器             正反器                  正反器                  正反器
//
// 切成五段、中間四排正反器（管線，docs/npu-spec.md 4.2）：第 j 個週期給 acc，第 j + 4 個週期看到 result。
// 每個週期都可以給一個新的 acc，所以還是一個週期一個值，只是第一個晚 4 個週期出來；時脈的一格只要裝得下最長的那一段。
// mult、shift、zp、act_* 不跟著走：同一批值做完之前不能變。
//
// 標準答案是 C++ 的 requantize（src/npu/quant.cpp）。每一段也拉成輸出腳：分歧時看得到錯在哪一段。
module requant (
    input  logic               clk,
    input  logic signed [31:0] acc,      // 累加器的值（已經含 bias）
    input  logic signed [31:0] mult,     // 定點乘數 m（Q31：實際的意思是 m ÷ 2^31）
    input  logic signed [5:0]  shift,    // 位移 s，要在 [−31, 30]；正的左移、負的右移
    input  logic signed [7:0]  zp,       // 輸出的 zero point
    input  logic signed [7:0]  act_min,  // 活化範圍；要 act_min <= act_max
    input  logic signed [7:0]  act_max,
    output logic signed [31:0] shifted,  // 第 1 段：左移並夾值（1 個週期之後）
    output logic signed [31:0] high,     // 第 2 段：SRDHM（3 個週期之後：乘一個週期，捨入一個週期）
    output logic signed [31:0] scaled,   // 第 3 段：RDBPOT，也就是規格的 MBQM（4 個週期之後）
    output logic signed [7:0]  result    // 第 4 段：加 zero point、夾到活化範圍（和 scaled 同一個週期）
);
  localparam logic signed [31:0] INT32_MIN = 32'sh8000_0000;
  localparam logic signed [31:0] INT32_MAX = 32'sh7fff_ffff;

  // 位移拆成左移量與右移量：一個是 |s|，另一個是 0。
  logic [4:0] left, right;
  always_comb begin
    left  = shift > 0 ? shift[4:0] : 5'd0;
    right = shift < 0 ? 5'(-shift) : 5'd0;
  end

  // 第 1 段（規格 3.3）：左移最多 30 位，用 62 位元裝就不會掉位元，再夾回 int32。Step 20 的夾值器換個寬度就能用。
  logic signed [61:0] wide;
  logic signed [31:0] shifted_d;  // _d：這個週期算出來的新值，下一個上升緣才換上
  assign wide = 62'(acc) <<< left;
  sat_clamp #(.IN_W(62), .OUT_W(32)) u_sat_left (.value(wide), .lo(INT32_MIN), .hi(INT32_MAX), .result(shifted_d));

  // 第 2 段 SRDHM（規格 3.1）：shifted × mult ÷ 2^31，四捨五入。
  logic signed [63:0] product, nudged;
  logic signed [32:0] floored;
  logic signed [31:0] high_d, scaled_d;
  always_comb begin
    nudged  = product + (product >= 0 ? 64'sh4000_0000 : 64'sh1 - 64'sh4000_0000);
    // 算術右移 31 位是「向下取整」，規格的 ÷ 是「向 0 截斷」：負數而且除不盡時，兩者差 1，要補回來。
    // 除不盡 = 被丟掉的 31 個位元不全是 0。硬體裡沒有現成的除法，2 的次方就用「移位 ＋ 補 1」做。
    floored = nudged[63:31];
    if (nudged < 0 && nudged[30:0] != 0) floored = floored + 33'sd1;
    // 唯一放不進 int32 的情形：(−2^31) × (−2^31) = +2^62，得到 +2^31（最高兩個位元是 01），飽和成最大值。
    high_d = floored[32:31] == 2'b01 ? INT32_MAX : floored[31:0];
  end

  // 管線的四排正反器。不重置：還沒有值走到的時候是什麼都沒關係，寫不寫由外面的 valid 決定。
  always_ff @(posedge clk) begin
    shifted <= shifted_d;
    // 兩個 32 位元有號數的積要 64 位元。先各自延伸成 64 位元再乘：寫 shifted * mult 只會留下低 32 位元。
    product <= 64'(shifted) * 64'(mult);
    high    <= high_d;
    scaled  <= scaled_d;
  end

  // 第 3 段 RDBPOT（規格 3.2）：high ÷ 2^right，四捨五入，.5 遠離 0。
  logic [31:0] mask, remainder, threshold;
  always_comb begin
    mask      = (32'd1 << right) - 32'd1;               // right 個 1：被移掉的那幾個位元
    remainder = high & mask;
    threshold = (mask >> 1) + 32'(high[31]);            // 負數的門檻多 1：剛好 .5 時不進位，結果就遠離 0
    // >>> 是算術右移（補符號位元），但只在整個運算式都是有號數時才算數：同一行只要加上一個無號數，
    // 連 >>> 都會變成補 0。所以比較的結果（無號）要先 $signed()。這件事 -Wall 不會提醒。
    scaled_d = (high >>> right) + $signed(32'(remainder > threshold));
  end

  // 第 4 段（規格 3.4）：兩個有號數相加多留 1 位元，再夾到活化範圍。
  logic signed [npu_pkg::RQ_SUM_W-1:0] sum;
  assign sum = npu_pkg::RQ_SUM_W'(scaled) + npu_pkg::RQ_SUM_W'(zp);
  sat_clamp u_sat_act (.value(sum), .lo(act_min), .hi(act_max), .result(result));
endmodule
