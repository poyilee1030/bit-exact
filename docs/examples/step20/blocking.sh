#!/usr/bin/env bash
# docs/examples/step20/blocking.sh — 把延遲線的 <= 改成 =，看誰先發現、怎麼說。
# 在 /tmp/step20/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
rm -rf /tmp/step20/mut
mkdir -p /tmp/step20/mut
cp -r CMakeLists.txt include src test fw models rtl scripts /tmp/step20/mut/
cd /tmp/step20/mut
python3 - rtl/skew_delay.sv <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
for old in ("stage[0] <= d[r];", "stage[i] <= stage[i-1];"):
    if old not in s:
        sys.exit(f"突變沒發生：{p} 裡找不到「{old}」")
    s = s.replace(old, old.replace("<=", "="))
open(p, "w").write(s)
PY
echo "== 靜態檢查"
scripts/lint_rtl.sh 2>&1 | grep -E '^%Warning-BLKSEQ|^ +[0-9]+ \||^PASS|^FAIL' | sed "s|$PWD/||" || true
echo "== 關掉那條警告，照樣編、照樣跑"
sed -i '1i /* verilator lint_off BLKSEQ */' rtl/skew_delay.sv
cmake -S . -B build -G Ninja > /dev/null
cmake --build build --target bitexact_rtl_tests > /dev/null
build/test/rtl/bitexact_rtl_tests --gtest_filter='SkewDelay.RowRIsRCyclesLate' --gtest_print_time=0 2>&1 |
    grep -E '^週期|^\[  FAILED  \] SkewDelay' | awk '!seen[$0]++' || true
