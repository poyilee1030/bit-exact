#!/usr/bin/env bash
# tests/test_rtl_e2e.sh — RTL 的 NPU（Step 26）跑完小 CNN 的測試集，和 C++ 模型、NumPy 逐位元相同。
#
# 用法：tests/test_rtl_e2e.sh <bitexact 執行檔>
#   1. 300 張 × 7 層：RTL 的輸出與累加器 == NumPy；每張 2453 週期，每一層的統計 == 架構模型
#   2. 縮小的緩衝區：RTL 不切塊，明確拒絕（NPU 錯誤碼 7），不算出錯的答案
#   3. --explain 與 --wave：錄下一層的波形；用錯地方是用法錯誤
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法測試。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 1 ]] || { echo "用法：tests/test_rtl_e2e.sh <bitexact>" >&2; exit 2; }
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

check "小 CNN 300 張：RTL 跑完，每張 2453 週期" 0 "300 張，答對 287 張|^RTL.*每張 2453 週期（計算 1562），外部記憶體 4190 位元組" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --npu-model=rtl --dump "$WORK/dump.bin" --csv "$WORK/rtl.csv"
check "（上一項）300 張 × 7 層 == NumPy（輸出與累加器）" 0 "300 張 × 7 層全部相同" \
    python3 "$ROOT/scripts/e2e_compare.py" "$MODEL" "$IMAGES" "$WORK/dump.bin"
"$BITEXACT" npu-run "$MODEL" "$IMAGES" --npu-model=cycle --count 1 --csv "$WORK/cycle.csv" > /dev/null
check "每一層的計算、搬運、等待、總週期、流量 == 架構模型" 0 "" diff "$WORK/cycle.csv" "$WORK/rtl.csv"
check "緩衝區各 256 位元組：架構模型會切塊，RTL 明確拒絕" 2 "影像 0|第 0 層|RTL 不切塊|NPU 錯誤碼 7" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --count 1 --npu-model=rtl --npu-buffers=256,256,256 --dump "$WORK/none.bin"
check "（上一項）沒有留下半個傾印檔" 0 "" test ! -e "$WORK/none.bin"
check "比硬體大的緩衝區也拒絕：RTL 的大小編譯時就定了" 2 "8192" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --count 1 --npu-model=rtl --npu-buffers=16384,8192,8192
check "--explain --wave：印出 RTL 算的值，錄下第 2 層的波形" 0 "，RTL$|第 2 層" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --explain 0,2,1,2,3 --npu-model=rtl --wave "$WORK/l2.fst"
check "（上一項）波形檔不是空的" 0 "" test -s "$WORK/l2.fst"
check "--wave 開不起來時說原因" 2 "波形檔開不起來" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --explain 0,2,1,2,3 --npu-model=rtl --wave "$WORK/no/such/x.fst"
mkdir "$WORK/dir"
check "--wave 給一個目錄：說開不起來，不能裝作錄好了" 2 "波形檔開不起來" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --explain 0,2,1,2,3 --npu-model=rtl --wave "$WORK/dir"
cp "$WORK/l2.fst" "$WORK/keep.fst"
check "座標打錯：先說超出範圍，不蓋掉舊的波形檔" 2 "座標 \(99, 2, 3\) 超出這一層的輸出" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --explain 0,2,99,2,3 --npu-model=rtl --wave "$WORK/keep.fst"
check "（上一項）舊的檔案一個位元組都沒變" 0 "" cmp "$WORK/l2.fst" "$WORK/keep.fst"
check "--wave 只配 --explain" 2 "用法" "$BITEXACT" npu-run "$MODEL" "$IMAGES" --npu-model=rtl --wave "$WORK/x.fst"
check "--wave 只配 --npu-model=rtl" 2 "用法" \
    "$BITEXACT" npu-run "$MODEL" "$IMAGES" --explain 0,2,1,2,3 --npu-model=cycle --wave "$WORK/x.fst"

echo "test_rtl_e2e: $PASSED passed, $FAILED failed"
[[ "$FAILED" == 0 ]]
