#!/usr/bin/env bash
# docs/examples/step26/firmware.sh — 同一支韌體，NPU 換三種做法各跑一次。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
sha256sum build/dev/fw/npu_demo_irq.elf | cut -c1-16
for m in functional cycle rtl; do
    echo "== --npu-model=$m"
    build/dev/bitexact run build/dev/fw/npu_demo_irq.elf --npu-model=$m --max-insns 30000000 2>&1 |
        grep -E '^(correct|stats npu_cycles|stats irqs|PASS)' | sed 's#build/dev/fw/##'
done
