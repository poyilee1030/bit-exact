#!/usr/bin/env bash
# docs/examples/step17/late_done.sh — 讓 NPU 晚一個週期才完成（倒數的判斷差 1），看哪個測試抓得到。
# 在 /tmp/step17/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
rm -rf /tmp/step17/mut
mkdir -p /tmp/step17/mut
cp -r CMakeLists.txt include src test fw models /tmp/step17/mut/
python3 - /tmp/step17/mut/src/npu/device.cpp <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "    } else if (--job_->remaining > 0) {"
if old not in s:
    sys.exit("突變沒發生：src/npu/device.cpp 的寫法變了，要跟著改")
# 先比較再減：要走 T + 1 個週期才完成，但 CYCLES 照樣寫 T。
open(p, "w").write(s.replace(old, "    } else if (job_->remaining-- > 0) {  // 突變"))
PY
cmake -S /tmp/step17/mut -B /tmp/step17/mut/build -G Ninja -DBITEXACT_RTL=OFF > /dev/null
cmake --build /tmp/step17/mut/build --target bitexact_tests > /dev/null
echo "== 組語程式：store 之後第 59 條指令讀 STATUS"
/tmp/step17/mut/build/test/bitexact_tests --gtest_filter='System.Npu*' 2>&1 |
    grep -A3 -E '^  sys.hart\(\).reg\(1[123]\)' | grep -vE '^--$' || true
echo "== 裝置的單元測試"
/tmp/step17/mut/build/test/bitexact_tests --gtest_filter='NpuDevice.*' --gtest_brief=1 2>&1 |
    grep -E '^\[  (FAILED|PASSED)' || true
