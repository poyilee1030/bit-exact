#!/usr/bin/env bash
# docs/examples/step55/small.sh — 只合成一個小模組（DMA 窗口檢查），看三行 RTL 變成哪些元件。在 repo 根目錄執行（要先跑過 scripts/build_synth.sh）。
set -euo pipefail
T="${TOOLS:-$HOME/.local/synth}"
LIB="$T/lib/sky130_fd_sc_hd__tt_025C_1v80.lib"
OUT=/tmp/step55
mkdir -p "$OUT"
"$T/bin/yosys" -q -p "
read_slang -j 1 --top dma_window rtl/npu_pkg.sv rtl/dma_window.sv
synth -top dma_window -noabc
abc -liberty $LIB -D 5000 -dont_use *probe* -dont_use *lpflow*
opt_clean -purge
tee -q -o $OUT/stat.json stat -liberty $LIB -json"
python3 - "$OUT/stat.json" <<'P'
import json, sys
d = json.load(open(sys.argv[1]))["design"]
print(f"{d['num_cells']} 個元件、{d['area']:.0f} 平方微米、正反器 {d['sequential_area']:.0f}")
for name, n in sorted(d["num_cells_by_type"].items(), key=lambda kv: -kv[1])[:8]:
    print(f"{n:5}  {name.removeprefix('sky130_fd_sc_hd__')}")
P
