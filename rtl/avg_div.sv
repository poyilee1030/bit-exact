// 平均池化的除法：(|總和| ＋ 半個個數) ÷ 個數，捨去餘數，再把正負號放回去，就是 .5 遠離 0（docs/quant-spec.md 8.1）。
//
// 直式除法，從商的最高位元開始，一個週期算一個位元：減得了 個數 × 2^7 就減，這一位是 1；減不了，這一位是 0。
// 做完整個左移一位，下一個週期再減同一個數。空出來的最低位剛好放商：STEPS 個週期之後，最低的 8 位就是商。
//
//   step  0  1  …  7         呼叫者數 step，期間 sum、count 不能變；step = 7 的那個週期，quotient 就是答案。
//
// 前提：1 <= count <= 2^(CNT_W − 1)，而且 −128 × count <= sum <= 127 × count（int8 的總和一定是）。所以商最多 128，8 個位元剛好。
module avg_div #(
    parameter  int unsigned CNT_W  = npu_pkg::BUF_AW + 1,
    localparam int unsigned SUM_W  = CNT_W + npu_pkg::INT8_W,
    localparam int unsigned STEP_W = $clog2(npu_pkg::DIV_CYCLES)
) (
    input  logic                     clk,
    input  logic        [STEP_W-1:0] step,
    input  logic signed [ SUM_W-1:0] sum,
    input  logic        [ CNT_W-1:0] count,
    output logic signed [       8:0] quotient  // 9 位元：128 要先放得下，再由外面夾成 int8
);
  // work：高 CNT_W 位是還沒除完的部分，低 7 位是被除數剩下的位元與已經算好的商。
  // 還沒除完的部分永遠小於 2 × count <= 2^CNT_W；減完之後的餘數小於 count，再少一個位元也放得下，左移時剛好騰出空位。
  localparam int unsigned WORK_W = CNT_W + 7;
  logic [WORK_W-1:0] work_q, work, next_work;
  logic [CNT_W-1:0] top;
  logic [CNT_W-2:0] rest;
  logic fits;  // 減得了嗎：就是這個週期算出來的那一個商的位元
  always_comb begin
    work      = step == 0 ? WORK_W'(sum < 0 ? -sum : sum) + WORK_W'(count >> 1) : work_q;
    top       = work[WORK_W-1:7];
    fits      = top >= count;
    rest      = (CNT_W - 1)'(fits ? top - count : top);
    next_work = {rest, work[6:0], fits};
    quotient  = sum < 0 ? -$signed({1'b0, next_work[7:0]}) : $signed({1'b0, next_work[7:0]});
  end
  always_ff @(posedge clk) work_q <= next_work;
endmodule
