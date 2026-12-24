#!/usr/bin/env bash
# docs/examples/step26/locate.sh — 把 PE 的有號乘法改成無號，看回歸的定位指到哪裡。在 repo 根目錄執行；改的是 /tmp/step26 的副本。
set -euo pipefail
M=/tmp/step26/mut
rm -rf "$M"
mkdir -p "$M"
cp -r CMakeLists.txt include src test fw models rtl "$M"
python3 - "$M/rtl/pe.sv" <<'PY'
import sys
p = sys.argv[1]
s = open(p, encoding="utf-8").read()
old = "PSUM_W'(w) * PSUM_W'(x_in)"
assert s.count(old) == 1, "突變沒發生"
open(p, "w", encoding="utf-8").write(s.replace(old, "PSUM_W'($unsigned(w)) * PSUM_W'(x_in)"))
PY
cmake -S "$M" -B "$M/build" -G Ninja -DCMAKE_BUILD_TYPE=Release > /dev/null
cmake --build "$M/build" --target bitexact > "$M/build.log" 2>&1 || { tail -n 30 "$M/build.log" >&2; exit 1; }
"$M/build/bitexact" npu-run models/tiny_cnn.bin models/test_inputs.bin --npu-model=rtl | head -n 2
python3 scripts/locate_failure.py rtl-e2e --bitexact "$M/build/bitexact"
