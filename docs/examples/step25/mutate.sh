#!/usr/bin/env bash
# docs/examples/step25/mutate.sh — DMA 與池化最常見的三種寫錯，看測試指到哪裡。在 repo 根目錄執行。
set -euo pipefail
source docs/examples/rtl_mutate.sh
mut_setup step25
mutate "DMA 少搬最後一筆不滿 8 個位元組的資料" rtl/dma.sv "(LEN_W + 1)'(at) + (LEN_W + 1)'(BUS) >= (LEN_W + 1)'(bytes);" "(LEN_W + 1)'(at) + (LEN_W + 1)'(2 * BUS) > (LEN_W + 1)'(bytes);" 'NpuCore.TinyCnn'
mutate "平均直接截斷，沒有補半個除數" rtl/ppu.sv "(sum > 0 ? sum + half : sum - half)" "(sum > 0 || half != 0 ? sum : sum)" 'Ppu.AverageRoundsHalfAwayFromZero'
mutate "平均除以窗口大小，不是圖裡的點數" rtl/ppu.sv "+ CNT_W'(in_image);" "+ CNT_W'(1);" 'Ppu.PaddingIsNotCounted'
