#!/usr/bin/env bash
# docs/examples/step41/quantum.sh — 對時的間隔、速度、中斷延遲。在 repo 根目錄執行（先用 Release 建好 build/rel）。
for q in 1 10 100 1000; do
    echo "== 每 $q 步對時一次"
    build/rel/bitexact-tlm run build/rel/fw/npu_rtos_bg.elf --max-insns 30000000 --stats --quantum "$q" 2>&1 |
        grep -E '^correct|background [0-9]|條指令|中斷線' | sed 's/^STATS */  /; s/^stats /  /; s/^correct/  correct/'
done
