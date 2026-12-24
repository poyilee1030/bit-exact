#!/usr/bin/env bash
# docs/examples/step28/coverage.sh — 官方測試與 200 支隨機程式，各碰到規格的多少。
set -euo pipefail
scripts/run_isa_coverage.sh --bitexact build/dev/bitexact --count 200 --seed 1
