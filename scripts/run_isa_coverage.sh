#!/usr/bin/env bash
# scripts/run_isa_coverage.sh — 指令集的功能覆蓋率：官方測試、隨機程式、兩者合併，三欄並列（Step 28）。
#
# 用法：scripts/run_isa_coverage.sh --bitexact <路徑> [--count C] [--seed S] [--random-logs <目錄>] [--floor <下限檔>]
#   --count、--seed  隨機程式的數目與第一個種子，預設 200、1（scripts/run_random.sh）
#   --random-logs    隨機程式的紀錄已經有了（run_random.sh --logs），直接用，不重跑
#   --floor          和 spec/coverage_floor.toml 的下限比，低於就回傳 1（只對預設的種子與數目有意義）
#
# 官方測試的清單由 scripts/run_riscv_tests.sh 寫出（沒有就先跑一次）。沒發生過的情況逐條列在最後。
# 結束碼：0 = 算好了、1 = 紀錄讀不懂或隨機程式和 Spike 不同，或低於下限、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BITEXACT=""; COUNT=200; SEED=1; RANDOM_LOGS=""; FLOOR=()
die2() { echo "無法量測：$*" >&2; exit 2; }

while [[ $# -gt 0 ]]; do
    [[ $# -ge 2 ]] || die2 "$1 後面要接一個值（用法見腳本開頭）"
    case "$1" in
        --bitexact) BITEXACT="$2" ;;
        --count) COUNT="$2" ;;
        --seed) SEED="$2" ;;
        --random-logs) RANDOM_LOGS="$2" ;;
        --floor) FLOOR=(--floor "$2") ;;
        *) die2 "不認得的參數：$1（用法見腳本開頭）" ;;
    esac
    shift 2
done
[[ -n "$BITEXACT" && -x "$BITEXACT" ]] || die2 "要用 --bitexact 指定建好的執行檔"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
LIST="$ROOT/build/riscv-tests/tests.list"
[[ -s "$LIST" ]] || bash "$ROOT/scripts/run_riscv_tests.sh" --bitexact "$BITEXACT" > "$WORK/riscv.log" 2>&1 || true
[[ -s "$LIST" ]] || die2 "官方測試建不出來：$(tail -n 1 "$WORK/riscv.log")"

mkdir "$WORK/official"
while IFS= read -r elf; do
    # 通不通過在這裡不重要（那是 riscv-tests 那一項的事）；只要紀錄。
    "$BITEXACT" run "$elf" --max-insns 100000 --trace "$WORK/official/$(basename "$elf").log" > /dev/null 2>&1 || true
done < "$LIST"

if [[ -z "$RANDOM_LOGS" ]]; then
    RANDOM_LOGS="$WORK/random"
    bash "$ROOT/scripts/run_random.sh" --bitexact "$BITEXACT" --count "$COUNT" --seed "$SEED" --logs "$RANDOM_LOGS" || exit $?
fi
compgen -G "$RANDOM_LOGS/seed*.log" > /dev/null || die2 "$RANDOM_LOGS 裡沒有紀錄（先跑 scripts/run_random.sh --logs）"

python3 "$ROOT/scripts/isa_coverage.py" --missing --set 官方測試 "$WORK"/official/*.log --set 隨機程式 "$RANDOM_LOGS"/seed*.log \
    ${FLOOR[@]+"${FLOOR[@]}"}
