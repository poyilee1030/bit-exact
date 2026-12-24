#!/usr/bin/env bash
# docs/examples/step41/same.sh — FreeRTOS 上的推論（NPU、計時器、兩種中斷都用到），兩個執行檔比。在 repo 根目錄執行（先用 Release 建好 build/rel）。
for bin in bitexact bitexact-tlm; do
    echo "== $bin"
    build/rel/$bin run build/rel/fw/npu_rtos_bg.elf --max-insns 30000000 2>&1 | grep -E 'infer|background |npu_cycles|correct|PASS'
done
