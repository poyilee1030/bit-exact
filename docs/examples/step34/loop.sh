#!/usr/bin/env bash
# docs/examples/step34/loop.sh — 規格裡的迴圈例子：只有 BHT，與加上 BTB。在 repo 根目錄執行。
set -euo pipefail
scripts/pipeline_cases.py | sed -n -e '/^== loop_bht/,/^總週期/p' -e '/^== loop_btb/,/^總週期/p'
