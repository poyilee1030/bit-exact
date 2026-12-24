#!/usr/bin/env bash
# docs/examples/step27/batch.sh — 回歸裡的那 200 支：和 Spike 逐指令比。
set -euo pipefail
scripts/run_random.sh --bitexact build/dev/bitexact --count 200 --seed 1
