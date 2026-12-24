#!/usr/bin/env bash
# docs/examples/step35/race.sh — 同一支程式的兩種等法，計時器設在 1 到 40 步之後各一輪。在 repo 根目錄執行（要先建置過 build/dev）。
for v in wfi_race wfi_race_bad; do
    echo "== $v"
    build/dev/bitexact run "build/dev/test/asm/$v.elf" --max-insns 100000 --stats 2>&1 | grep -vE '條指令、|解碼快取'
done
