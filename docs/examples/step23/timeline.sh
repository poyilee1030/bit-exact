#!/usr/bin/env bash
# docs/examples/step23/timeline.sh — 錄下例子 B 的波形，印成「一個週期一行」。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
rm -rf /tmp/step23/waves
BITEXACT_WAVES=/tmp/step23/waves build/dev/test/rtl/bitexact_rtl_tests --gtest_filter='GemmRtl.ExampleB' --gtest_brief=1 > /dev/null
scripts/wave_table.py /tmp/step23/waves/gemm_ExampleB.fst --from 1 --to 30 \
    u_ctrl.state:IDLE,LOAD,STREAM,DRAIN,REQUANT=狀態 cnt k_base m_base \
    'out_valid[0]=寫0' 'out_valid[1]=寫1' 'out_acc[0]:s=累加0' 'out_acc[1]:s=累加1' 'out_data[0]:s=輸出0' 'out_data[1]:s=輸出1'
