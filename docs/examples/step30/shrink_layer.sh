#!/usr/bin/env bash
# docs/examples/step30/shrink_layer.sh — RTL 各改壞一個地方，隨機的層抓到之後自動縮短。在 repo 根目錄執行。
set -euo pipefail
source docs/examples/rtl_mutate.sh
mut_setup step30
show() { mutate "$1" "$2" "$3" "$4" 'NpuRandom.ThreeModelsAgree' '^第一個不同|：輸入 |^    ' | sed -E 's/、zero point.*//; s/ build\/dev.*//'; }
show "部分和的暫存器少 1 位元" rtl/pe.sv "psum_out <= mac;" "psum_out <= PSUM_W'(\$signed(mac[PSUM_W-2:0]));"
show "平均直接截斷，沒有補半個除數" rtl/ppu.sv "(sum > 0 ? sum + half : sum - half)" "(sum > 0 || half != 0 ? sum : sum)"
show "bias 每一塊都加一次" rtl/acc_bank.sv ": mem[wr_row];" ": mem[wr_row] + ACC_W'(bias[c]);"
