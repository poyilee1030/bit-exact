#!/usr/bin/env bash
# docs/examples/step29/mutate.sh — 同一批突變，斷言和「做完再比答案」各在第幾個週期發現。在 repo 根目錄執行。
#
# 跑的是隨機的層（NpuRandom）。每個突變印兩件事：第一條叫的斷言（換成週期）、第一個比出不同的層與它的週期範圍。
set -euo pipefail
source docs/examples/rtl_mutate.sh
mut_setup step29

both() {  # both <說明> <檔案> <原文> <改成>
    local out
    out="$(mutate "$1" "$2" "$3" "$4" 'NpuRandom.ThreeModelsAgree' '^\[[0-9]+\] %Error|^第一個不同|這一層是模擬的')"
    awk 'NR == 1 { print; next }
         /%Error/ && !a { t = $1; gsub(/[][]/, "", t); sub(/.*Assertion failed in ([^ ]*u_sva\.)?/, ""); a = sprintf("  斷言  週期 %d：%s", t / 10, $0) }
         /^第一個不同/ && !d { d = "  比對  " substr($0, 1, 200) }
         /這一層是模擬的/ && !w { sub(/^ */, ""); sub(/（.*/, ""); w = $0 }
         END { print a ? a : "  斷言  沒有叫"; print d; print "        " w }' <<<"$out"
}
both "排空少等一個週期" rtl/gemm_ctrl.sv "P_W'(2 * N - 3);" "P_W'(2 * N - 4);"
both "計數器多數一個" rtl/gemm_ctrl.sv "last = cnt == dim_p - 1'b1;" "last = cnt == dim_p;"
both "DMA 少搬最後一筆" rtl/dma.sv "(LEN_W + 1)'(at) + (LEN_W + 1)'(BUS) >= (LEN_W + 1)'(bytes);" "(LEN_W + 1)'(at) + (LEN_W + 1)'(2 * BUS) > (LEN_W + 1)'(bytes);"
both "DMA 沒等回應，位址就往前" rtl/dma.sv "else if (mem_ack) at <=" "else if (mem_req) at <="
both "輸出沒有擋超出 M 的行" rtl/gemm.sv "requant && col_on[c];" "requant;"
both "部分和的暫存器少 1 位元" rtl/pe.sv "psum_out <= mac;" "psum_out <= PSUM_W'(\$signed(mac[PSUM_W-2:0]));"
both "平均直接截斷，沒有補半個除數" rtl/ppu.sv "(sum > 0 ? sum + half : sum - half)" "(sum > 0 || half != 0 ? sum : sum)"
