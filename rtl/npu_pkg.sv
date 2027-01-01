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
  // 再量化切成 RQ_STAGES + 1 段，段與段之間是正反器：累加值讀出來之後，第 RQ_STAGES 個週期寫進 OBUF（規格 4.2）。
  localparam int unsigned RQ_STAGES = 4;
  // 緩衝區與累加器是 SRAM：這個週期給位址，第 RD_STAGES 個週期才用得到值（SRAM 一個週期，接著存進正反器）。
  localparam int unsigned RD_STAGES = 2;
  // 平均池化的除法一個週期算商的一個位元。平均的絕對值最多 128，8 個位元就夠（規格第 5 節）。
  localparam int unsigned DIV_CYCLES = 8;
  // 累加器：WBUF 是 8 KiB 時 K <= 8180，乘積和的絕對值 <= 8180 × 32640 < 2^28，加上 int32 的 bias 不超過 2^32，
  // 33 位元有號數放得下。累加器存的是乘積和（32 位元），讀出來之後才加 bias 變成 33 位元，那時再看有沒有超出 int32。
  localparam int unsigned ACC_W = 33;
  // 累加器的列數（規格的 ACC_ROWS）：一塊最多 256 個輸出位置。
  localparam int unsigned ACC_ROWS = 256;
  // 計數器的寬度：P <= 256、K <= 8180、M <= 1024。
  localparam int unsigned P_W = 9;
  localparam int unsigned K_W = 14;
  localparam int unsigned M_W = 11;
  // 三塊緩衝區各 8 KiB：位址 13 位元。一塊 SRAM 是 512 列 × 4 個位元組，4 塊並排剛好 8 KiB。形狀的一邊 <= 1024：11 位元。
  localparam int unsigned BUF_AW = 13;
  localparam int unsigned SRAM_ROWS = 512;
  localparam int unsigned DIM_W = 11;
  // 輸入座標有號：窗口最多伸到圖的左邊、上面 8180 格，或右邊、下面 1024 + 8180 格，15 位元；留 1 位元餘裕。
  localparam int unsigned COORD_W = 16;
  // 外部記憶體一個週期搬幾個位元組（規格第 9 節）。
  localparam int unsigned BUS_BYTES = 8;
  // 一次搬運的位元組數：最多是層紀錄 8 + 44 + 8192，14 位元。
  localparam int unsigned LEN_W = 14;
  // 檢查 DMA 視窗時一段的長度：整個輸入張量，最多 2^22 個位元組（要搬的只是用得到的那幾列），23 位元。
  localparam int unsigned SPAN_W = 23;
endpackage
/* verilator lint_on UNUSEDPARAM */
