#!/usr/bin/env bash
# docs/examples/step13/avg_truncate.sh — 把 avg_pool 的除法改成直接截斷（C++ 的 /），看逐層比對停在哪一層。
# 在 /tmp/step13/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
rm -rf /tmp/step13/mut
mkdir -p /tmp/step13/mut
cp -r CMakeLists.txt include src test fw /tmp/step13/mut/
python3 - /tmp/step13/mut/src/npu/layers.cpp <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "return sum > 0 ? (sum + count / 2) / count : (sum - count / 2) / count;"
if old not in s:
    sys.exit("突變沒發生：src/npu/layers.cpp 的寫法變了，要跟著改")
open(p, "w").write(s.replace(old, "return sum / count;  // 突變：截斷，沒有四捨五入"))
PY
cmake -S /tmp/step13/mut -B /tmp/step13/mut/build -G Ninja -DBITEXACT_RTL=OFF > /dev/null
cmake --build /tmp/step13/mut/build --target bitexact > /dev/null
tests/test_e2e_cnn.sh /tmp/step13/mut/build/bitexact 2>&1 | grep -vE '^\s*\| *$' || true
