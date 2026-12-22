#!/usr/bin/env bash
# docs/examples/step15/skew.sh — 讓 skew 少一個週期（第 r 列的輸入早一個週期進陣列），看哪個測試、哪個輸出先錯。
# 在 /tmp/step15/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
rm -rf /tmp/step15/mut
mkdir -p /tmp/step15/mut
cp -r CMakeLists.txt include src test fw models /tmp/step15/mut/
python3 - /tmp/step15/mut/src/npu/mac_array.cpp <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "const auto p = static_cast<int64_t>(t - s) - r;"
if old not in s:
    sys.exit("突變沒發生：src/npu/mac_array.cpp 的寫法變了，要跟著改")
# 第 1 列以後晚 r − 1 個週期（應該是 r）：部分和和輸入對不齊。
open(p, "w").write(s.replace(old, "const auto p = static_cast<int64_t>(t - s) - (r > 0 ? r - 1 : 0);  // 突變"))
PY
cmake -S /tmp/step15/mut -B /tmp/step15/mut/build -G Ninja -DBITEXACT_RTL=OFF > /dev/null
cmake --build /tmp/step15/mut/build --target bitexact_tests > /dev/null
echo "== 規格 4.3 的例子 A（週期數與數值）"
/tmp/step15/mut/build/test/bitexact_tests --gtest_filter='MacArray.ExampleA*' 2>&1 |
    grep -E 'Which is: \{ -?[0-9]|^\[  FAILED  \] MacArray.*\(' || true
echo "== 卷積向量（1000 組）"
/tmp/step15/mut/build/test/bitexact_tests --gtest_filter='CycleVectors.Conv2d*' 2>&1 |
    grep -E '第一個不同|累加器：|輸出：|組有不同' || true
