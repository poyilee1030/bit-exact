#!/usr/bin/env bash
# docs/examples/step36/spike.sh — 同一個 ELF 在 Spike 上。在 repo 根目錄執行（要先建置過 build/dev、裝好 Spike）。
spike --isa=rv32im_zicsr --priv=m -m0x80000000:0x1000000 build/dev/fw/two_tasks.elf | sed 's/^stats //'
