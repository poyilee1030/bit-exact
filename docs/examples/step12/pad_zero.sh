#!/usr/bin/env bash
# docs/examples/step12/pad_zero.sh — 把 padding 改成「填 0」（而不是填輸入的 zero point），看向量比對指出哪個座標。
# 在 /tmp/step12/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
rm -rf /tmp/step12/mut
mkdir -p /tmp/step12/mut
cp -r CMakeLists.txt include src test fw /tmp/step12/mut/
# 圖外的點不再跳過，而是當成輸入值 0：貢獻 w × (0 − zero_point)，zero point 不是 0 時就錯了。
python3 - /tmp/step12/mut/src/npu/conv.cpp <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "                            if (iy < 0 || iy >= is.h || ix < 0 || ix >= is.w) continue;\n"
new = ("                            const bool outside = iy < 0 || iy >= is.h || ix < 0 || ix >= is.w;  // 突變\n"
       "                            auto x_at = [&](int c) -> int64_t { return outside ? 0 : input.at(n, iy, ix, c); };\n")
if old not in s:
    sys.exit("突變沒發生：src/npu/conv.cpp 的寫法變了，要跟著改")
s = s.replace(old, new).replace("int64_t{input.at(n, iy, ix, ic)}", "x_at(ic)")
open(p, "w").write(s)
PY
cmake -S /tmp/step12/mut -B /tmp/step12/mut/build -G Ninja -DBITEXACT_RTL=OFF > /dev/null
cmake --build /tmp/step12/mut/build --target bitexact_tests > /dev/null
/tmp/step12/mut/build/test/bitexact_tests --gtest_filter='ConvVectors.*' 2>&1 |
    grep -E '第一個不同|形狀：|累加器：|輸出：|組有不同' || true
