// 夾值：result = value 夾在 [lo, hi] 裡（飽和，saturate）。純組合邏輯：沒有時脈，輸入一變、輸出跟著變。
//
// 用在再量化的最後一步（docs/quant-spec.md 第 3.4 節）：int32 的結果加上 zero point 之後，夾到活化範圍的 int8。
// 呼叫者要保證 lo <= hi（規格的 act_min <= act_max；C++ 的 requantize 會檢查）。
//
// #( … ) 是參數，像 C++ 的樣板參數：在「產生電路」的時候就決定，不是執行時的輸入。
module sat_clamp #(
    parameter int unsigned IN_W  = npu_pkg::RQ_SUM_W,
    parameter int unsigned OUT_W = npu_pkg::INT8_W
) (
    // signed 要自己寫：logic 預設是無號數，少了它，−1 會被當成很大的正數來比較。
    input  logic signed [IN_W-1:0]  value,
    input  logic signed [OUT_W-1:0] lo,
    input  logic signed [OUT_W-1:0] hi,
    output logic signed [OUT_W-1:0] result
);
  // always_comb：描述一塊組合邏輯。每一條路都要給 result 一個值；漏掉一條，工具會報錯
  // （硬體得「記住舊值」才做得到，那就不是組合邏輯了）。
  always_comb begin
    // IN_W'(lo)：把 lo 轉成 IN_W 位元。lo 是有號數，所以補的是符號位元（−128 還是 −128）。
    // 不寫的話 -Wall 會說兩邊寬度不同；C++ 會默默升成 int，這裡要自己說清楚。
    if (value < IN_W'(lo)) result = lo;
    else if (value > IN_W'(hi)) result = hi;
    // 走到這裡，value 一定放得進 OUT_W 位元：高位元全是符號的重複，丟掉不會改變值。
    else result = value[OUT_W-1:0];
  end
endmodule
