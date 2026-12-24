#!/usr/bin/env bash
# docs/examples/step38/rtos.sh — FreeRTOS 上的推論，100 張。在 repo 根目錄執行（要先建置過 build/dev；約 10 秒）。
build/dev/bitexact run build/dev/fw/npu_rtos_bg.elf --max-insns 30000000 2>&1 | grep -vE '^(layer|pred)' | sed 's/^stats //'
