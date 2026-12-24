#!/usr/bin/env bash
# docs/examples/step33/view.sh — 第 32 章的小程式，有 forwarding，印迴圈的一圈。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
mkdir -p /tmp/step33
riscv64-unknown-elf-gcc -march=rv32im_zicsr_zifencei -mabi=ilp32 -nostdlib -nostartfiles \
    -T test/asm/elf_sample.ld docs/examples/step32/small.S -o /tmp/step33/small.elf
build/dev/bitexact run /tmp/step33/small.elf --cpu-model=pipeline --pipeline-view 5:10
