#!/usr/bin/env bash
# scripts/code_coverage.sh — 模擬器的程式碼覆蓋率：哪幾行從來沒跑過（Step 28）。
#
# 用法：scripts/code_coverage.sh [--count C] [--out <目錄>]
#   用 GCC 的 --coverage 另外建一份（build/cov），官方測試與 C 支隨機程式（預設 200）各量一次，再合併。
#   只看執行指令的核心：src/{hart,decode,csr,trap}.cpp。--out 留下合併之後的 HTML 報告（build/cov-report）。
#
# 結束碼：0 = 量好了、2 = 無法量測（沒有 gcovr、建置失敗）。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
COUNT=200; OUT="$ROOT/build/cov-report"
die2() { echo "無法量測：$*" >&2; exit 2; }
while [[ $# -gt 0 ]]; do
    [[ $# -ge 2 ]] || die2 "$1 後面要接一個值（用法見腳本開頭）"
    case "$1" in --count) COUNT="$2" ;; --out) OUT="$2" ;; *) die2 "不認得的參數：$1" ;; esac
    shift 2
done
OUT="$(realpath -m -- "$OUT")"   # 下面要換目錄：相對路徑先換成絕對的
command -v gcovr > /dev/null || die2 "找不到 gcovr（sudo apt install gcovr）"

B="$ROOT/build/cov"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
{ cmake -S "$ROOT" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ -DCMAKE_C_COMPILER=gcc \
      -DBITEXACT_COVERAGE=ON -DBITEXACT_RTL=OFF && cmake --build "$B" --target bitexact; } > "$WORK/build.log" 2>&1 ||
    die2 "建置失敗：$(tail -n 5 "$WORK/build.log")"
BX="$B/bitexact"

cd "$ROOT"   # gcovr 的 --filter 是相對於現在的目錄，不是相對於 --root：在別的目錄跑會一行都對不上
FILES=(--filter 'src/(hart|decode|csr|trap)\.cpp$')
clean() { find "$B" -name '*.gcda' -delete; }
snapshot() { gcovr --root "$ROOT" --object-directory "$B" "${FILES[@]}" --json "$WORK/$1.json" "$B" > /dev/null 2>&1 || die2 "gcovr 失敗"; }

clean
bash "$ROOT/scripts/run_riscv_tests.sh" --bitexact "$BX" > /dev/null 2>&1 || die2 "官方測試沒有全過"
snapshot official
clean
bash "$ROOT/scripts/run_random.sh" --bitexact "$BX" --count "$COUNT" > "$WORK/random.log" 2>&1 || die2 "$(tail -n 1 "$WORK/random.log")"
snapshot random

show() { echo "== $1"; shift; gcovr --root "$ROOT" "$@" "${FILES[@]}" 2> /dev/null | sed -n '/^File/,$p' | grep -v '^-*$'; }
show "官方測試" -a "$WORK/official.json"
show "隨機程式（$COUNT 支）" -a "$WORK/random.json"
show "合併" -a "$WORK/official.json" -a "$WORK/random.json"
mkdir -p "$OUT" || die2 "建不出目錄 $OUT"
gcovr --root "$ROOT" -a "$WORK/official.json" -a "$WORK/random.json" "${FILES[@]}" --html-details "$OUT/index.html" > /dev/null 2>&1 ||
    die2 "寫不出網頁版：$OUT"
echo "網頁版：${OUT#"$ROOT"/}/index.html"
