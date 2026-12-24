#!/usr/bin/env bash
# docs/examples/step31/cases.sh — 檢查全部的手畫例子，只印 load-use 那一張圖與結論。在 repo 根目錄執行。
set -euo pipefail
scripts/pipeline_cases.py | sed -n -e '/^== load_use/,/^總週期/p' -e '/個例子/p'
