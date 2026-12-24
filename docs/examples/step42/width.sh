#!/usr/bin/env bash
# docs/examples/step42/width.sh — 匯流排變寬，NPU 快多少（沒有人搶）。在 repo 根目錄執行（先用 Release 建好 build/rel）。
for w in 4 8 16; do
    echo "寬 $w 位元組：100 張共 $(build/rel/bitexact-tlm run build/rel/fw/npu_demo_irq.elf --max-insns 30000000 --bus=at --bus-width=$w 2>/dev/null | sed -n 's/^stats npu_cycles //p') 個 NPU 週期"
done
