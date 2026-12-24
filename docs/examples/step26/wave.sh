#!/usr/bin/env bash
# docs/examples/step26/wave.sh — 錄下影像 0 第 3 層（ReLU）的波形，印成「一個週期一行」；連續相同的週期收成一行。在 repo 根目錄執行。
set -euo pipefail
mkdir -p /tmp/step26
build/dev/bitexact npu-run models/tiny_cnn.bin models/test_inputs.bin --explain 0,3,0,0,0 --npu-model=rtl --wave /tmp/step26/layer3.fst > /dev/null
scripts/wave_table.py /tmp/step26/layer3.fst --from 1 \
    stage:閒著,啟動,讀紀錄,讀輸入,計算,寫輸出=階段 mem_req mem_ack mem_write done |
    awk '{ row = $0; sub(/^ *[0-9]+ /, "", row) }
         NR > 1 && row == prev { same++; next }
         same { print "   ⋮  （同上 " same " 個週期）"; same = 0 }
         { print; prev = row }
         END { if (same) print "   ⋮  （同上 " same " 個週期）" }'
