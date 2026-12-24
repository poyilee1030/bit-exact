// 把功能覆蓋率掛上去（bind 的說明見 rtl/sva/bind_gemm.sv）。
bind npu_core npu_core_cov #(.N(N)) u_cov (.*);
bind gemm_ctrl gemm_ctrl_cov u_cov (.clk, .rst_n, .state(3'(state)));
