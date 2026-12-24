#!/usr/bin/env bash
# docs/examples/step42/contend.sh — 三種等 NPU 的方法，誰等了誰。在 repo 根目錄執行（先用 Release 建好 build/rel）。
for e in npu_demo_poll npu_demo_irq npu_rtos_bg; do
    echo "== $e"
    build/rel/bitexact-tlm run build/rel/fw/$e.elf --max-insns 30000000 --stats --bus=at 2>&1 |
        grep -E '匯流排|核心：|DMA ：|^correct' | sed 's/^STATS */  /; s/^correct/  correct/'
done
