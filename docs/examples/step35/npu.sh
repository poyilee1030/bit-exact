#!/usr/bin/env bash
# docs/examples/step35/npu.sh — 中斷版的 NPU 韌體，100 張。在 repo 根目錄執行（要先建置過 build/dev；約 10 秒）。
build/dev/bitexact run build/dev/fw/npu_demo_irq.elf --max-insns 30000000 --stats 2>&1 | grep -E '^correct|^stats|^PASS|wfi'
