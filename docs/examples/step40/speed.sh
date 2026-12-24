#!/usr/bin/env bash
# docs/examples/step40/speed.sh — 兩個執行檔的速度。在 repo 根目錄執行（要先用 Release 建好 build/rel）。
for bin in bitexact bitexact-tlm; do
    build/rel/$bin run build/rel/fw/bench-O2.elf --max-insns 100000000 --stats 2>&1 | grep '條指令、' | sed "s/^STATS */$bin：/"
done
