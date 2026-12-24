#!/usr/bin/env bash
# docs/examples/step32/view.sh — 組譯 small.S，印出迴圈一圈的管線圖。在 repo 根目錄執行（要先建置過 build/dev）。
# 那一章還沒有 forwarding，所以要關掉。
set -euo pipefail
mkdir -p /tmp/step32
riscv64-unknown-elf-gcc -march=rv32im_zicsr_zifencei -mabi=ilp32 -nostdlib -nostartfiles \
    -T test/asm/elf_sample.ld docs/examples/step32/small.S -o /tmp/step32/small.elf
build/dev/bitexact run /tmp/step32/small.elf --cpu-model=pipeline --no-forwarding --pipeline-view 5:10
