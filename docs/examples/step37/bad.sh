#!/usr/bin/env bash
# docs/examples/step37/bad.sh — 三種故意出錯的版本。在 repo 根目錄執行（要先建置過 build/dev）。
for v in stack assert trap; do build/dev/bitexact run "build/dev/fw/rtos_queue_$v.elf" --max-insns 20000000 2>&1 | grep -E '^(STACK|ASSERT|TRAP|FAIL)'; done
