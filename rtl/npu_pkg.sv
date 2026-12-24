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
  // 累加器：WBUF 是 8 KiB 時 K <= 8180，乘積和的絕對值 <= 8180 × 32640 < 2^28，加上 int32 的 bias 不超過 2^32，
  // 33 位元有號數放得下。所以可以一路加到底，最後再看有沒有超出 int32。
  localparam int unsigned ACC_W = 33;
  // 累加器的列數（規格的 ACC_ROWS）：一塊最多 256 個輸出位置。
  localparam int unsigned ACC_ROWS = 256;
  // 計數器的寬度：P <= 256、K <= 8180、M <= 1024。
  localparam int unsigned P_W = 9;
  localparam int unsigned K_W = 14;
  localparam int unsigned M_W = 11;
endpackage
/* verilator lint_on UNUSEDPARAM */
