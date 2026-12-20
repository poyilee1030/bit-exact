#!/usr/bin/env bash
# docs/examples/step19/requant.sh — 改壞再量化的捨入（剛好一半時一律進位），看一鍵回歸怎麼指出出錯的地方。
# 在 /tmp/step19/repo 複製一份 repo 再改，repo 本身不動。在 repo 根目錄執行。
set -uo pipefail
rm -rf /tmp/step19
mkdir -p /tmp/step19
D=/tmp/step19/repo
git clone -q --shared . "$D"
git ls-files -co --exclude-standard -z | grep -zv '^third_party/' | tar --null -T - -cf - | tar -xf - -C "$D"
python3 - "$D/src/npu/quant.cpp" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "return (x >> exponent) + (remainder > threshold ? 1 : 0);"
if old not in s:
    sys.exit("突變沒發生：src/npu/quant.cpp 的寫法變了，要跟著改")
open(p, "w").write(s.replace(old, "return (x >> exponent) + (remainder >= threshold ? 1 : 0);  // 突變"))
PY
REGRESS_INNER=1 REGRESS_COMPILERS=gcc bash "$D/scripts/regress.sh" --only build-gcc,e2e-cnn
echo "（regress.sh 的結束碼：$?）"
