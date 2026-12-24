#!/usr/bin/env bash
# tests/test_npu_rtos.sh — Step 38：推論變成 FreeRTOS 的一個工作，結果和一般的韌體相同，而且同時有別的工作在跑。
#
# 用法：tests/test_npu_rtos.sh <bitexact 執行檔> <fw 建置目錄（有 npu_rtos_*.elf）> [--no-rtl]
#   NPU 的三種模型都跑：功能、架構（cycle）、RTL（執行檔沒有 RTL 時加 --no-rtl）
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -ge 2 ]] || { echo "用法：tests/test_npu_rtos.sh <bitexact> <fw 建置目錄> [--no-rtl]" >&2; exit 2; }
BX="$1"; FW="$2"; MODES="functional cycle rtl"
[[ "${3:-}" == "--no-rtl" ]] && MODES="functional cycle"
[[ -x "$BX" ]] || { echo "無法量測：找不到 $BX（先建置）" >&2; exit 2; }
for v in bg idle noirq; do
    [[ -f "$FW/npu_rtos_$v.elf" ]] || { echo "無法量測：找不到 $FW/npu_rtos_$v.elf（先建置）" >&2; exit 2; }
done

PASSED=0; FAILED=0
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; FAILED=$((FAILED + 1)); }
run() { # 名字 ELF 模型
    rc=0; "$BX" run "$FW/$2" --npu-model="$3" --max-insns 30000000 > "$WORK/$1.out" 2> "$WORK/$1.err" || rc=$?
    grep -E '^(layer|pred|correct) ' "$WORK/$1.out" > "$WORK/$1.res" || true
}
stat_of() { sed -n "s/^stats $2 //p" "$WORK/$1.out"; }

python3 "$ROOT/scripts/npu_fw_reference.py" --bitexact "$BX" --count 100 > "$WORK/ref.txt" ||
    { echo "無法量測：產生標準答案失敗" >&2; exit 2; }

for mode in $MODES; do
    run "$mode" npu_rtos_bg.elf "$mode"
    if [[ "$rc" == 0 ]] && cmp -s "$WORK/$mode.res" "$WORK/ref.txt" && grep -qx 'background ok' "$WORK/$mode.out"; then
        pass "NPU $mode 模型：100 張的每層檢查碼與預測都和功能模型相同；背景的答案也都對"
    else
        fail "NPU $mode 模型（結束碼 $rc）："
        { diff "$WORK/ref.txt" "$WORK/$mode.res" | sed 's/^/    | /' | head -10; } || true
        { sed 's/^/    ! /' "$WORK/$mode.err" | head -4; } || true
    fi
done

per_image="$("$BX" npu-run "$ROOT/models/tiny_cnn.bin" "$ROOT/models/test_inputs.bin" --count 1 --npu-model=cycle |
    sed -n 's/^架構模型（N = 8）：每張 \([0-9]*\) 週期.*/\1/p')"
[[ -n "$per_image" ]] || { echo "無法量測：讀不到 npu-run 的每張週期數" >&2; exit 2; }
if [[ "$(stat_of cycle npu_cycles)" == "$((per_image * 100))" ]]; then
    pass "NPU 總週期 $((per_image * 100))，和沒有 RTOS 時相同"
else
    fail "NPU 總週期 '$(stat_of cycle npu_cycles)'，期待 $((per_image * 100))"
fi

if [[ "$(stat_of cycle rounds)" -ge 1 && "$(stat_of cycle background)" -gt 0 ]]; then
    pass "推論期間背景做了 $(stat_of cycle rounds) 輪（$(stat_of cycle background) 步）"
else
    fail "背景沒有進度：$(stat_of cycle rounds) 輪"
fi

if [[ "$MODES" == *rtl* ]]; then
    if cmp -s "$WORK/rtl.out" "$WORK/cycle.out"; then pass "RTL 和架構模型：印的每一個字都相同，每個工作的步數也是"; else
        fail "RTL 和架構模型的輸出不同：$(diff "$WORK/rtl.out" "$WORK/cycle.out" | head -4)"; fi
fi

# 沒有背景工作：那段時間變成閒置，推論的結果不變。
run idle npu_rtos_idle.elf cycle
if [[ "$rc" == 0 ]] && cmp -s "$WORK/idle.res" "$WORK/ref.txt" && [[ "$(stat_of idle background)" == 0 && "$(stat_of idle idle)" -gt 0 ]]; then
    pass "沒有背景工作時，閒置 $(stat_of idle idle) 步"
else
    fail "沒有背景工作的版本（結束碼 $rc）：$(grep '^stats' "$WORK/idle.out" | tr '\n' ' ')"
fi

# NPU 的中斷沒開：不會有人叫醒，要逾時、說出哪一層、以非 0 結束。
run noirq npu_rtos_noirq.elf cycle
if [[ "$rc" == 1 ]] && grep -qx 'npu error -1 (TIMEOUT) at image 0 layer 0' "$WORK/noirq.out"; then
    pass "NPU 的中斷沒開：$(cat "$WORK/noirq.out")"
else
    fail "逾時的版本（結束碼 $rc）：$(head -3 "$WORK/noirq.out" "$WORK/noirq.err")"
fi

echo "test_npu_rtos：$PASSED 過、$FAILED 沒過"
[[ "$FAILED" == 0 ]]
