#!/usr/bin/env bash
# scripts/lint_rtl.sh — 用 Verilator 檢查 rtl/ 的每個模組：語法、位元寬度、該用 <= 卻用 =、沒接的訊號…
#
# 用法：scripts/lint_rtl.sh [RTL 目錄]      （預設 rtl/）
# 每個 .sv 檔（*_pkg.sv 除外）的模組名和檔名相同，各當一次頂層；其他模組由 -y 在同一個目錄裡找。
# -Wall 打開風格類的警告；Verilator 預設有警告就以失敗結束，所以「通過」就是一條警告都沒有。
#
# 結束碼：0 = 全部沒有警告、1 = 有警告或錯誤、2 = 無法檢查（沒有 Verilator、目錄裡沒有模組）。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ $# -gt 1 ]] || [[ "${1:-}" == -* ]]; then
    echo "用法：scripts/lint_rtl.sh [RTL 目錄]" >&2
    exit 2
fi
RTL="${1:-$ROOT/rtl}"
if ! command -v verilator >/dev/null 2>&1; then
    echo "找不到 verilator：跑 scripts/build_verilator.sh（docs/setup.md）" >&2
    exit 2
fi

shopt -s nullglob
PKGS=("$RTL"/*_pkg.sv)
N=0
FAILED=0
for f in "$RTL"/*.sv; do
    if [[ "$f" == *_pkg.sv ]]; then continue; fi
    top="$(basename "$f" .sv)"
    N=$((N + 1))
    if verilator --lint-only -Wall -y "$RTL" --top-module "$top" ${PKGS[@]+"${PKGS[@]}"} "$f"; then
        echo "PASS  $top"
    else
        echo "FAIL  $top"
        FAILED=$((FAILED + 1))
    fi
done
if [[ "$N" -eq 0 ]]; then
    echo "$RTL 裡沒有任何模組" >&2
    exit 2
fi
echo "檢查 $N 個模組、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]] || exit 1
