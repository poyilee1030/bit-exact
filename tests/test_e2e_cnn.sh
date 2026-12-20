#!/usr/bin/env bash
# tests/test_e2e_cnn.sh — 入庫的小 CNN（models/tiny_cnn.bin）跑完整個測試集：C++ 的每一層和 NumPy 逐位元相同。
#
# 用法：tests/test_e2e_cnn.sh <bitexact 執行檔>
# 300 張測試影像（models/test_inputs.bin）× 7 層，每一層的輸出與累加器都比；兩邊的分類結果也要相同，
# 而且等於 docs/baseline.md 記的 287 張（模型檔被換掉時這裡會先知道）。
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法測試。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 1 ]] || { echo "用法：tests/test_e2e_cnn.sh <bitexact>" >&2; exit 2; }
BITEXACT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
[[ -x "$BITEXACT" ]] || { echo "無法測試：找不到 $BITEXACT" >&2; exit 2; }
MODEL="$ROOT/models/tiny_cnn.bin"
IMAGES="$ROOT/models/test_inputs.bin"
EXPECT_RIGHT=287

PASSED=0
FAILED=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

check() {
    local desc="$1" want="$2" patterns="$3"
    shift 3
    local out rc=0 ok=1 p
    out="$("$@" 2>&1)" || rc=$?
    [[ "$rc" == "$want" ]] || ok=0
    IFS='|' read -ra pats <<<"$patterns"
    for p in "${pats[@]}"; do
        [[ -z "$p" ]] && continue
        grep -qE -- "$p" <<<"$out" || { ok=0; echo "  輸出缺少：$p"; }
    done
    if [[ "$ok" == 1 ]]; then
        echo "PASS  $desc"; PASSED=$((PASSED + 1))
    else
        echo "FAIL  $desc（結束碼 $rc，期待 $want）"; sed 's/^/    | /' <<<"$out"; FAILED=$((FAILED + 1))
    fi
}

check "C++ 跑完 300 張" 0 "300 張，答對 $EXPECT_RIGHT 張" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --dump "$WORK/dump.bin"
check "每一層都和 NumPy 相同、分類結果相同" 0 \
    "300 張 × 7 層全部相同|C\+\+ 答對 $EXPECT_RIGHT/300，NumPy 答對 $EXPECT_RIGHT/300" \
    python3 "$ROOT/scripts/e2e_compare.py" "$MODEL" "$IMAGES" "$WORK/dump.bin"

echo "test_e2e_cnn: $PASSED passed, $FAILED failed"
[[ "$FAILED" == 0 ]]
