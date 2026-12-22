#!/usr/bin/env bash
# docs/examples/step16/halo.sh — 每一段少搬一列輸入（halo 少一列），看哪個測試、哪一層先錯。
# 在 /tmp/step16/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
rm -rf /tmp/step16/mut
mkdir -p /tmp/step16/mut
cp -r CMakeLists.txt include src test fw models /tmp/step16/mut/
python3 - /tmp/step16/mut/src/npu/tiling.cpp <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "(y1 - 1) * g.stride_h - g.pad_top + g.fh));"
if old not in s:
    sys.exit("突變沒發生：src/npu/tiling.cpp 的寫法變了，要跟著改")
# 窗口有 FH 列，這裡只搬 FH − 1 列：每一段的最後一列輸出少了窗口的最下面一列。
open(p, "w").write(s.replace(old, "(y1 - 1) * g.stride_h - g.pad_top + g.fh - 1));  // 突變"))
PY
cmake -S /tmp/step16/mut -B /tmp/step16/mut/build -G Ninja -DBITEXACT_RTL=OFF > /dev/null
cmake --build /tmp/step16/mut/build > /dev/null
echo "== 規格 9.2 的例子 D（每一段要的輸入列）"
/tmp/step16/mut/build/test/bitexact_tests --gtest_filter='Tiling.ExampleD*' 2>&1 |
    grep -A2 -E '^  (plan\.tiles|st\.)' | grep -vE '^--$' || true
echo "== 小 CNN 5 張、緩衝區各 256 位元組，和 NumPy 逐層比"
/tmp/step16/mut/build/bitexact npu-run models/tiny_cnn.bin models/test_inputs.bin --count 5 --npu-model=cycle \
    --npu-buffers=256,256,256 --dump /tmp/step16/mut/dump.bin > /dev/null
python3 scripts/e2e_compare.py models/tiny_cnn.bin models/test_inputs.bin /tmp/step16/mut/dump.bin --count 5 |
    grep -E '第一個不同|C\+\+|NumPy|第 [0-9] 層' | head -12 || true
