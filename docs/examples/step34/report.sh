#!/usr/bin/env bash
# docs/examples/step34/report.sh — 三支 C 程式 × 三種預測器的 CPI。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
scripts/report_cpi.py --bitexact build/dev/bitexact build/dev/fw/{crc32,sort,matmul}-O2.elf
