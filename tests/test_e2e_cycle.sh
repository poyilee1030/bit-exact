#!/usr/bin/env bash
# tests/test_e2e_cycle.sh — 切塊（Step 16）：緩衝區變小時，NPU 的架構模型照樣和 NumPy 逐位元相同，週期與流量照公式。
#
# 用法：tests/test_e2e_cycle.sh <bitexact 執行檔>
#   1. 入庫的小 CNN、100 張，緩衝區各 256、128 位元組（每一層都要切）：每一層 == NumPy
#   2. scripts/report_npu.py：三種緩衝區大小，C++ 每一層的塊數、計算、搬運、等待、總週期、流量 == 規格的公式
#   3. 緩衝區小到連最小的塊都放不下：拒收，說出第幾層與錯誤碼
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法測試。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 1 ]] || { echo "用法：tests/test_e2e_cycle.sh <bitexact>" >&2; exit 2; }
BITEXACT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
[[ -x "$BITEXACT" ]] || { echo "無法測試：找不到 $BITEXACT" >&2; exit 2; }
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

for size in 256 128; do
    check "小 CNN 100 張、緩衝區各 $size 位元組：架構模型跑完" 0 "100 張，答對|IBUF $size、WBUF $size、OBUF $size" \
        "$BITEXACT" npu-run "$MODEL" "$IMAGES" --count 100 --npu-model=cycle --npu-buffers="$size,$size,$size" \
        --dump "$WORK/dump_$size.bin"
    check "（上一項）100 張 × 7 層 == NumPy" 0 "100 張 × 7 層全部相同" \
        python3 "$ROOT/scripts/e2e_compare.py" "$MODEL" "$IMAGES" "$WORK/dump_$size.bin" --count 100
done
check "三種緩衝區大小：每一層的週期與流量 == 規格的公式" 0 "C\+\+ 每一層都和公式相同|128／128／128 . 30 . 3596 . 562 . 1132 . 5290 . 4350" \
    python3 "$ROOT/scripts/report_npu.py" "$MODEL" --bitexact "$BITEXACT" --images "$IMAGES"
check "緩衝區各 64 位元組：第 6 層連最小的塊都放不下" 2 "第 6 層|放不進|NPU 錯誤碼 7" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --count 1 --npu-model=cycle --npu-buffers=64,64,64

echo "test_e2e_cycle: $PASSED passed, $FAILED failed"
[[ "$FAILED" == 0 ]]
