#!/usr/bin/env bash
# docs/examples/step28/before.sh — 同一張表，換回 Step 27 的產生器：列出隨機程式還缺的（不看官方測試）。
# 舊的產生器從 git 取出來，放在 /tmp/step28/old；repo 本身不動。
set -euo pipefail
OLD=/tmp/step28/old
rm -rf "$OLD"; mkdir -p "$OLD"
REV="$(git log --format=%H --diff-filter=A -- scripts/run_random.sh | tail -n 1)"   # Step 27 的 commit
git archive "$REV" scripts test/asm | tar -x -C "$OLD"
cp scripts/run_random.sh scripts/diff_spike.sh "$OLD/scripts/"                       # 只要舊的產生器與外框
"$OLD/scripts/run_random.sh" --bitexact "$PWD/build/dev/bitexact" --count 200 --seed 1 --logs /tmp/step28/old-logs
scripts/isa_coverage.py --set "舊的產生器" /tmp/step28/old-logs/seed*.log --missing |
    sed -n '/^合計/p; /還沒發生過/,$p' | sed -E 's/（(RV32I|M|Zicsr|特權規格),.*//'
