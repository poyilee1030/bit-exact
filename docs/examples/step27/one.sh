#!/usr/bin/env bash
# docs/examples/step27/one.sh — 種子 3 的程式長什麼樣子：開頭、一個迴圈、一次例外。
set -euo pipefail
S=/tmp/step27/seed3.S
mkdir -p /tmp/step27
scripts/gen_random_rv32.py --seed 3 -o "$S"
scripts/gen_random_rv32.py --seed 3 | cmp - "$S" && echo "再產生一次：逐位元組相同"
sed -n '1,5p' "$S"
echo "    …"
sed -n '34,58p' "$S"
