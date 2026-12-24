#!/usr/bin/env bash
# docs/examples/step36/two.sh — 兩個工作輪流跑。在 repo 根目錄執行（要先建置過 build/dev）。
build/dev/bitexact run build/dev/fw/two_tasks.elf --max-insns 20000000 2>&1 | sed 's/^stats //'
