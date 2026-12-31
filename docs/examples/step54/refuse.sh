#!/usr/bin/env bash
# docs/examples/step54/refuse.sh — 同一層送兩次：視窗少一個位元組，再剛好貼齊。一個週期一行。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
rm -rf /tmp/step54/waves
BITEXACT_WAVES=/tmp/step54/waves "${BUILD:-build/dev}/test/rtl/bitexact_rtl_tests" --gtest_filter='NpuCoreWindow.TwentyBytes' --gtest_brief=1 > /dev/null
scripts/wave_table.py /tmp/step54/waves/core_WindowTwenty.fst --from 1 --to 14 \
    stage:閒著,啟動,讀紀錄,讀輸入,計算,寫輸出=階段 start_cnt=第幾段 check_addr=起點 check_bytes=長度 dma_limit=視窗到 inside_window=在裡面 refused=擋下 mem_req
