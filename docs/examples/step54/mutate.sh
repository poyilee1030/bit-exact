#!/usr/bin/env bash
# docs/examples/step54/mutate.sh — 把電路裡的檢查弄壞，看是誰叫的。在 repo 根目錄執行。
#
# 每一種印兩行：測試第一次看到什麼不對；電路真的伸出去時，斷言第一次抓到的位址。
set -euo pipefail
source docs/examples/rtl_mutate.sh
mut_setup step54
T='NpuCoreWindow.*:-NpuCoreWindow.ChecksTheWhole*'
break_it() {
    mutate "$1" "$2" "$3" "$4" "$T" '沒有擋下來|應該是 C_START|overflow"|個週期換|DMA 要碰|DMA 的位址' > "$M/out.log" || { cat "$M/out.log"; return 1; }
    head -n 1 "$M/out.log"
    grep -m 1 -oE '沒有擋下來|花了.*C_START|舉起了 overflow|第 [0-9]+ 個週期換' "$M/out.log" | sed 's/^/  測試：/; s/週期換$/週期換掉接腳，答案就不對/'
    { grep -m 1 -oE '(DMA 要碰|DMA 的位址).*' "$M/out.log" || echo "沒有叫"; } | sed 's/^/  斷言：/'
}
break_it "拿掉檢查" rtl/dma_window.sv "assign ok   = addr >= base" "assign ok   = 1'b1 || addr >= base"
break_it "輸出那一段查成輸入" rtl/npu_core.sv "        check_addr  = out_from;" "        check_addr  = in_from;"
break_it "前面查到的沒有記住" rtl/npu_core.sv "outside <= state == START && (outside || !inside_window);" "outside <= state == START && !inside_window;"
break_it "加法只有 32 位元" rtl/dma_window.sv "{1'b0, addr} + 33'(bytes) - 33'd1" "{1'b0, addr + 32'(bytes) - 32'd1}"
break_it "搬的時候又去看接腳" rtl/npu_core.sv "        seg_addr  = out_from;" "        seg_addr  = out_addr;"
break_it "上一層的溢位算到被擋的這一層" rtl/npu_core.sv " && !use_ppu && !refused;" " && !use_ppu;"
