#!/usr/bin/env bash
# docs/examples/step22/mutate.sh — 把 MAC 陣列改壞三次，看測試指到第幾個週期、哪一個 PE。在 repo 根目錄執行。
set -euo pipefail
source docs/examples/rtl_mutate.sh
mut_setup step22
mutate "斜切少一個週期" rtl/skew_delay.sv "assign q[r] = stage[r-1];" "assign q[r] = r == 1 ? d[r] : stage[r-2 > 0 ? r-2 : 0];" \
    'MacArrayRtl.ExampleA'
mutate "部分和的暫存器少 1 位元" rtl/pe.sv "psum_out <= mac;" "psum_out <= PSUM_W'(\$signed(mac[PSUM_W-2:0]));" \
    'MacArrayRtl.LargestPartialSums'
mutate "權重當成無號數" rtl/pe.sv "PSUM_W'(w)" "PSUM_W'(\$unsigned(w))" 'MacArrayRtl.ExampleA'
