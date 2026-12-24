#!/usr/bin/env bash
# docs/examples/step37/queue.sh — FreeRTOS 上的兩個工作與一個佇列。在 repo 根目錄執行（要先建置過 build/dev）。
build/dev/bitexact run build/dev/fw/rtos_queue_ok.elf --max-insns 20000000 --stats 2>&1 | grep -vE '條指令、|解碼快取' | sed 's/^stats //'
