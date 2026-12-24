#!/usr/bin/env bash
# scripts/rtl_coverage.sh — RTL 的行、翻轉、功能覆蓋率：還有什麼沒測到（Step 29）。
#
# 用法：scripts/rtl_coverage.sh [--layers N] [--first S] [--floor <下限檔>]
#   用 -DBITEXACT_RTL_COVERAGE=ON 另外建一份（build/rtlcov），固定的測試與 N 個隨機層（預設 1000，種子從 S 起）
#   各量一次，再合併；不會發生的點與理由在 spec/rtl_coverage.toml。計數檔留在 build/rtlcov/cov/{fixed,random}/。
#
# 結束碼：0 = 每個洞都有理由、1 = 有缺口或低於下限、2 = 無法量測（建置失敗、測試沒過）。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LAYERS=1000; FIRST=1; FLOOR=()
die2() { echo "無法量測：$*" >&2; exit 2; }
while [[ $# -gt 0 ]]; do
    [[ $# -ge 2 ]] || die2 "$1 後面要接一個值（用法見腳本開頭）"
    case "$1" in --layers) LAYERS="$2" ;; --first) FIRST="$2" ;; --floor) FLOOR=(--floor "$2") ;; *) die2 "不認得的參數：$1" ;; esac
    shift 2
done

[[ "$LAYERS" =~ ^[0-9]{1,9}$ && "$FIRST" =~ ^[0-9]{1,18}$ ]] || die2 "--layers、--first 要是整數：$LAYERS、$FIRST"

B="$ROOT/build/rtlcov"; T="$B/test/rtl/bitexact_rtl_tests"; COV="$B/cov"
LOG="$(mktemp)"
trap 'rm -f "$LOG"' EXIT
{ cmake -S "$ROOT" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBITEXACT_RTL_COVERAGE=ON &&
  cmake --build "$B" --target bitexact_rtl_tests; } > "$LOG" 2>&1 || die2 "建置失敗：$(tail -n 5 "$LOG")"

rm -rf "$COV"
measure() {  # measure <名字> <gtest 的篩選>
    BITEXACT_RTL_COV="$COV/$1" BITEXACT_RTL_LAYERS="$LAYERS" BITEXACT_RTL_FIRST="$FIRST" "$T" --gtest_filter="$2" > "$LOG" 2>&1 ||
        die2 "測試沒過，先看它：$T --gtest_filter='$2'"$'\n'"$(grep -m 3 -E '第一個不同|斷言|Error' "$LOG" || tail -n 5 "$LOG")"
}
# 故意違規的那些測試（Sva）不算：它們不是在測設計。
measure fixed '-NpuRandom.ThreeModelsAgree:Sva.*'
measure random 'NpuRandom.ThreeModelsAgree'
grep -h '^隨機 ' "$LOG" || true
python3 "$ROOT/scripts/rtl_coverage.py" --set 固定的測試 "$COV"/fixed/*.dat --set 隨機的層 "$COV"/random/*.dat ${FLOOR[@]+"${FLOOR[@]}"}
