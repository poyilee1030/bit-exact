#!/usr/bin/env bash
# docs/examples/step24/mutate.sh — 位址產生最常見的三種寫錯，看測試指到哪裡。在 repo 根目錄執行。
set -euo pipefail
source docs/examples/rtl_mutate.sh
mut_setup step24
mutate "圖外送輸入 zero point，而不是 0" rtl/npu_compute.sv "- npu_pkg::XOFF_W'(in_zp) : '0;" "- npu_pkg::XOFF_W'(in_zp) : npu_pkg::XOFF_W'(in_zp);" 'LayerCompute.Conv2dVectors'
mutate "圖外沒有擋，直接照位址讀" rtl/npu_compute.sv "assign x[r] = in_image[r] ?" "assign x[r] = in_image[r] || 1'b1 ?" 'LayerCompute.Conv2dVectors'
mutate "換列時忘了回到那一列的開頭" rtl/addr_gen.sv "org     <= row_org + org_dy;" "org     <= org + org_dy;" 'AddrGen.AsymmetricPadding'
