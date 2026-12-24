#!/usr/bin/env bash
# docs/examples/step32/programs.sh — 三支 C 程式：C++ 逐週期的模型與 Python 的公式各算一次。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
mkdir -p /tmp/step32
for p in crc32 sort matmul; do
    echo "== $p-O2"
    build/dev/bitexact run "build/dev/fw/$p-O2.elf" --cpu-model=pipeline --trace "/tmp/step32/$p.log" 2>&1 >/dev/null | grep PIPELINE
    python3 scripts/golden/pipeline.py --trace "/tmp/step32/$p.log"
done
