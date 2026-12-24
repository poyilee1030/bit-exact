#!/usr/bin/env bash
# docs/examples/step21/mutate.sh — 把再量化單元的三個細節各改壞一次，看測試說錯在哪一段、錯幾組。
# 在 /tmp/step21/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
M=/tmp/step21/mut
rm -rf "$M"
mkdir -p "$M"
cp -r CMakeLists.txt include src test fw models rtl "$M"
cmake -S "$M" -B "$M/build" -G Ninja -DCMAKE_BUILD_TYPE=Release > /dev/null
mutate() {  # 說明、原本的文字、改成的文字
    echo "== $1"
    cp rtl/requant.sv "$M/rtl/requant.sv"
    python3 - "$M/rtl/requant.sv" "$2" "$3" <<'PY'
import sys
p, old, new = sys.argv[1:]
s = open(p, encoding="utf-8").read()
if s.count(old) != 1:
    sys.exit(f"突變沒發生：找不到（或不只一處）「{old}」")
open(p, "w", encoding="utf-8").write(s.replace(old, new))
PY
    cmake --build "$M/build" --target bitexact_rtl_tests > /dev/null
    # 沒有任何一行符合（突變沒被抓到、測試跑不起來）時 grep 回 1，整支腳本就停在這裡（測試本身紅是預期的）。
    { "$M/build/test/rtl/bitexact_rtl_tests" --gtest_filter='Requant.CommittedVectors:Requant.RandomMillion' 2>&1 || true; } |
        grep -E '^第一個不同|^共|^  (SRDHM|RDBPOT)'
}
mutate "向 0 截斷 → 直接算術右移" "floored + 33'sd1" "floored + 33'sd0"
mutate ".5 遠離 0 → 門檻不分正負" "(mask >> 1) + 32'(high[31])" "(mask >> 1)"
mutate "漏掉 \$signed：>>> 變成補 0" "\$signed(32'(remainder > threshold))" "32'(remainder > threshold)"
