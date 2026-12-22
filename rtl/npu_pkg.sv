// NPU 的共用常數與寬度。package 像 C++ 的 namespace 加上一組 constexpr：其他模組用 npu_pkg::名字 取用。
//
// 依據：docs/npu-spec.md 第 2 節（硬體參數）、docs/quant-spec.md 第 2 節（量化參數的範圍）。
// 每個頂層模組只會用到其中幾個常數，沒用到的不算錯：只在這個檔案裡關掉這一種警告。
/* verilator lint_off UNUSEDPARAM */
package npu_pkg;
  // MAC 陣列是 N×N 個 PE。
  localparam int unsigned ARRAY_N = 8;
  // 一個 int8 的寬度。
  localparam int unsigned INT8_W = 8;
  // 減過 zero point 的輸入 x' = x − zp：x、zp 都在 [−128, 127]，所以 x' 在 [−255, 255]，8 位元放不下，要 9 位元。
  localparam int unsigned XOFF_W = 9;
  // 再量化最後一步「MBQM 的結果（int32）＋ 輸出 zero point（int8）」：兩個有號數相加，比較寬的那個多 1 位元才不會溢位。
  localparam int unsigned RQ_SUM_W = 33;
endpackage
/* verilator lint_on UNUSEDPARAM */
