#!/usr/bin/env bash
# docs/examples/step31/wrong.sh — 把 load_use 的 add 畫成不用等（少一個 ID），看檢查抓不抓得到。
# 在 /tmp/step31 的副本裡改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
mkdir -p /tmp/step31
old="004081b3 2 3 5 6 7 add x3, x1, x4"
grep -qF "$old" test/vectors/pipeline_cases.txt || { echo "找不到那一行：例子改過了，要跟著改" >&2; exit 2; }
sed "s/$old/004081b3 2 3 4 5 6 add x3, x1, x4/" test/vectors/pipeline_cases.txt > /tmp/step31/cases.txt
scripts/pipeline_cases.py --cases /tmp/step31/cases.txt | sed -n '/個例子/,$p'
