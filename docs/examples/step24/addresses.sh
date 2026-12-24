#!/usr/bin/env bash
# docs/examples/step24/addresses.sh — 錄下 5×5 例子的位址產生器，印成「一個週期一行」。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
rm -rf /tmp/step24/waves
BITEXACT_WAVES=/tmp/step24/waves build/dev/test/rtl/bitexact_rtl_tests --gtest_filter='AddrGen.SmallExample' --gtest_brief=1 > /dev/null
scripts/wave_table.py /tmp/step24/waves/addr_gen_SmallExample.fst --from 2 --to 18 \
    loading streaming 'off:s' 'iy0:s=窗口iy' 'ix0:s=窗口ix' 'org:s' \
    'in_image[0]=圖內0' 'addr[0]:s=位址0' 'in_image[4]=圖內4' 'addr[4]:s=位址4' 'in_image[7]=圖內7' 'addr[7]:s=位址7'
