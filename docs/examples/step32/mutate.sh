#!/usr/bin/env bash
# docs/examples/step32/mutate.sh — 在 /tmp 的副本裡把模型改壞一處（第一版真的有的錯），看哪些測試抓得到。
# 在 repo 根目錄執行（要裝好工具鏈；不需要 Verilator、Spike）。大約一分鐘。
# 第 34 章把那一行改寫成認編號，這裡跟著改成「認種類」：同一個錯，抓到它的單元測試比第 32 章多。
set -euo pipefail
D=/tmp/step32/mutate
rm -rf "$D"; mkdir -p "$D"
cp -r CMakeLists.txt src include test tests scripts spec fw models "$D"
python3 - "$D/src/pipeline.cpp" <<'PY'
import sys
s = open(sys.argv[1], encoding="utf-8").read()
old = "return now_[open_when_].item && now_[open_when_].item->serial == last_;"
if s.count(old) != 1:
    sys.exit("找不到那一行：模型的寫法變了，要跟著改")
open(sys.argv[1], "w", encoding="utf-8").write(s.replace(old, "return now_[open_when_].item && (is_jump(now_[open_when_].item->op) || now_[open_when_].item->drain);"))
PY
cmake -S "$D" -B "$D/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBITEXACT_RTL=OFF >"$D/cmake.log" 2>&1
cmake --build "$D/build" >"$D/build.log" 2>&1
"$D/build/test/bitexact_tests" --gtest_filter='Pipeline*' 2>&1 | grep -E '^\[  (PASSED|FAILED)  \] .*(Pipeline|tests?\.)' | grep -v 'ms)' || true
bash "$D/tests/test_pipeline_model.sh" "$D/build/bitexact" "$D/build" 100 >"$D/model.log" 2>&1 || true
echo "C 程式：$(grep -cE '^same .*-O' "$D/model.log") 支和公式相同；隨機程式：$(grep -c '^FAIL random' "$D/model.log") 支不同"
