#!/usr/bin/env bash
# tests/test_cycle_vs_functional.sh — NPU 的架構模型（Step 15）和功能模型、NumPy 參考實作逐位元相同，週期數照規格。
#
# 用法：tests/test_cycle_vs_functional.sh <bitexact_tests 執行檔> <bitexact 執行檔>
#   1. Phase 3 的卷積向量（卷積、depthwise 各 1000 組）：架構模型 == NumPy
#   2. 入庫的小 CNN、300 張：npu-run --npu-model=cycle 的每一層 == NumPy；每張 2453 週期（規格 9.1）
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法測試。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 2 ]] || { echo "用法：tests/test_cycle_vs_functional.sh <bitexact_tests> <bitexact>" >&2; exit 2; }
TESTS="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
BITEXACT="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"
[[ -x "$TESTS" && -x "$BITEXACT" ]] || { echo "無法測試：找不到 $TESTS 或 $BITEXACT" >&2; exit 2; }
MODEL="$ROOT/models/tiny_cnn.bin"
IMAGES="$ROOT/models/test_inputs.bin"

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
        echo "FAIL  $desc（結束碼 $rc，期待 $want）"; sed 's/^/    | /' <<<"$out" | tail -40; FAILED=$((FAILED + 1))
    fi
}

check "卷積向量：架構模型 == NumPy（各 1000 組）" 0 "PASSED.*2 tests" \
    "$TESTS" --gtest_filter='CycleVectors.*' --gtest_brief=1
check "小 CNN 300 張：架構模型跑完，每張 2453 週期" 0 "300 張，答對 287 張|每張 2453 週期（計算 1562）" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --npu-model=cycle --dump "$WORK/dump.bin"
check "小 CNN 300 張 × 7 層：架構模型 == NumPy" 0 "300 張 × 7 層全部相同" \
    python3 "$ROOT/scripts/e2e_compare.py" "$MODEL" "$IMAGES" "$WORK/dump.bin"

echo "test_cycle_vs_functional: $PASSED passed, $FAILED failed"
[[ "$FAILED" == 0 ]]
