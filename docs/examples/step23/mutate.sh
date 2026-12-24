#!/usr/bin/env bash
# docs/examples/step23/mutate.sh — 矩陣乘法引擎最常見的三種寫錯，看測試指到哪裡。在 repo 根目錄執行。
set -euo pipefail
source docs/examples/rtl_mutate.sh
mut_setup step23
mutate "排空少等一個週期" rtl/gemm_ctrl.sv "P_W'(2 * N - 3);" "P_W'(2 * N - 4);" 'GemmRtl.ExampleB'
mutate "bias 每一塊都加一次" rtl/acc_bank.sv ": mem[wr_row];" ": mem[wr_row] + ACC_W'(bias[c]);" 'GemmRtl.ExampleB'
mutate "計數器多數一個（該減 1 的地方忘了減）" rtl/gemm_ctrl.sv "last = cnt == dim_p - 1'b1;" "last = cnt == dim_p;" 'GemmRtl.ExampleB'
