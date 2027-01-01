// 把斷言掛到矩陣乘法引擎上。bind 目標模組 檢查模組 實例名(接腳)：等於在目標模組裡面多寫一行實例化，
// 但寫在外面，設計的檔案不用改。接腳可以接目標模組裡面的任何訊號，不只是它的輸出入（.* 照名字接）。
bind sram_1rw1r sram_sva #(.A_W(A_W)) u_sva (.*);
bind gemm_ctrl gemm_ctrl_sva #(.N(N)) u_sva (.*);
// gemm 裡的陣列與累加器照「後面」的時間走（d）：控制訊號晚 RD_STAGES 個週期的那一份。
bind gemm gemm_sva #(.N(N)) u_sva (
    .loading(d.loading), .streaming(d.streaming), .requant(d.requant), .k_base(d.k_base), .m_base(d.m_base), .*);
