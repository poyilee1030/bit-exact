#!/usr/bin/env bash
# docs/examples/step25/handshake.sh — 錄下一層 20 個位元組的 ReLU，印成「一個週期一行」；和上一行完全相同的週期收成一行。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
rm -rf /tmp/step25/waves
BITEXACT_WAVES=/tmp/step25/waves build/dev/test/rtl/bitexact_rtl_tests --gtest_filter='NpuCore.TwentyBytes' --gtest_brief=1 > /dev/null
scripts/wave_table.py /tmp/step25/waves/core_TwentyBytes.fst --from 1 --to 67 \
    stage:閒著,啟動,讀紀錄,讀輸入,計算,寫輸出=階段 mem_req mem_ack mem_write mem_addr mem_bytes 'mem_strb[0]=有效0' 'mem_strb[4]=有效4' done |
    awk '{ row = $0; sub(/^ *[0-9]+ /, "", row) }
         NR > 1 && row == prev { same++; next }
         same { print "   ⋮  （同上 " same " 個週期）"; same = 0 }
         { print; prev = row }'
