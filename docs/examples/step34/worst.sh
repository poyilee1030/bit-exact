#!/usr/bin/env bash
# docs/examples/step34/worst.sh — 排序最常猜錯的是哪幾條分支。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
mkdir -p /tmp/step34
build/dev/bitexact run build/dev/fw/sort-O2.elf --trace /tmp/step34/sort.log >/dev/null 2>&1
python3 docs/examples/step34/worst.py build/dev/fw/sort-O2.elf /tmp/step34/sort.log
