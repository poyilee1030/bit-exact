#!/usr/bin/env bash
# docs/examples/step35/spike.sh — 會睡死的那一支，拿到 Spike 上跑。在 repo 根目錄執行（要先建置過 build/dev、裝好 Spike）。
timeout 10 spike --isa=rv32im_zicsr_zifencei -m0x80000000:0x1000000 build/dev/test/asm/wfi_race_bad.elf
echo "Spike 的結束碼：$?"
