#!/usr/bin/env bash
# scripts/lint_rtl.sh — 用 Verilator 檢查 rtl/ 的每個模組：語法、位元寬度、該用 <= 卻用 =、沒接的訊號…
#
# 用法：scripts/lint_rtl.sh [RTL 目錄]      （預設 rtl/）
# 每個 .sv 檔（*_pkg.sv 除外）的模組名和檔名相同，各當一次頂層；其他模組由 -y 在同一個目錄裡找。
# sva/ 與 cov/ 有檔案時，另外和 npu_core 一起檢查一次。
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
# 斷言與功能覆蓋率（Step 29）：用 bind 掛在設計上，要和整個 npu_core 一起檢查。
EXTRA=("$RTL"/sva/*.sv "$RTL"/cov/*.sv)
if [[ ${#EXTRA[@]} -gt 0 ]]; then
    N=$((N + 1))
    if verilator --lint-only -Wall --assert --coverage-user -y "$RTL" --top-module npu_core ${PKGS[@]+"${PKGS[@]}"} \
        "$RTL/npu_core.sv" "${EXTRA[@]}"; then
        echo "PASS  npu_core ＋ sva、cov"
    else
        echo "FAIL  npu_core ＋ sva、cov"
        FAILED=$((FAILED + 1))
    fi
fi
if [[ "$N" -eq 0 ]]; then
    echo "$RTL 裡沒有任何模組" >&2
    exit 2
fi
echo "檢查 $N 個模組、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]] || exit 1
