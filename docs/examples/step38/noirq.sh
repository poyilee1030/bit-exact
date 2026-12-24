#!/usr/bin/env bash
# docs/examples/step38/noirq.sh — NPU 的中斷沒開。在 repo 根目錄執行（要先建置過 build/dev）。
build/dev/bitexact run build/dev/fw/npu_rtos_noirq.elf --max-insns 30000000 2>&1 | grep -v trap
