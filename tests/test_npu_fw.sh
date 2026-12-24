#!/usr/bin/env bash
# tests/test_npu_fw.sh — Step 18：韌體經驅動（fw/drivers/npu.c）跑完小 CNN，結果和功能模型一模一樣。
#
# 用法：tests/test_npu_fw.sh <bitexact 執行檔> <fw 建置目錄（有 npu_demo_*.elf）> [--no-spike | --rtl]
#   --rtl：NPU 換成 RTL（Step 26），同樣的 ELF、同樣的標準答案；只跑和 NPU 有關的情境
#   npu_demo_poll.elf：輪詢 STATUS 等每一層做完
#   npu_demo_irq.elf ：等 NPU 的中斷（wfi + 中斷處理程式）
#   npu_demo_bad.elf ：第 0 層故意給錯的 IN_C，韌體要讀到錯誤、印出來、以非 0 結束
#   npu_demo_cpu.elf ：同一支程式拿掉 NPU 的部分（只剩純 CPU 的計算），拿去和 Spike 逐指令比
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -ge 2 ]] || { echo "用法：tests/test_npu_fw.sh <bitexact> <fw 建置目錄> [--no-spike | --rtl]" >&2; exit 2; }
BX="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
FW="$(cd "$2" && pwd)"
SPIKE=1
MODES="functional cycle"  # NPU 用哪幾種模型
TIMED=cycle               # 其中哪一種照規格計時
case "${3:-}" in
    "") ;;
    --no-spike) SPIKE=0 ;;
    --rtl) SPIKE=0; MODES=rtl; TIMED=rtl ;;
    *) echo "用法：tests/test_npu_fw.sh <bitexact> <fw 建置目錄> [--no-spike | --rtl]" >&2; exit 2 ;;
esac
[[ -x "$BX" ]] || { echo "無法量測：找不到 $BX" >&2; exit 2; }
for e in poll irq bad cpu; do
    [[ -f "$FW/npu_demo_$e.elf" ]] || { echo "無法量測：$FW 裡沒有 npu_demo_$e.elf（先建置）" >&2; exit 2; }
done
if [[ "$SPIKE" == 1 ]]; then command -v spike >/dev/null 2>&1 || { echo "無法量測：找不到 spike（或加 --no-spike）" >&2; exit 2; }; fi

COUNT=100      # 韌體裡寫死的張數（fw/CMakeLists.txt 的 NPU_DEMO_IMAGES）
MAX=30000000   # 週期模型時 NPU 的每個週期都是一步：100 張約 790 萬步（輪詢或 wfi 迴圈佔一部分）；留足空間

PASSED=0
FAILED=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; FAILED=$((FAILED + 1)); }

python3 "$ROOT/scripts/npu_fw_reference.py" --bitexact "$BX" --count "$COUNT" > "$WORK/ref.txt" ||
    { echo "無法量測：產生標準答案失敗" >&2; exit 2; }
per_image="$("$BX" npu-run "$ROOT/models/tiny_cnn.bin" "$ROOT/models/test_inputs.bin" --count 1 --npu-model=cycle |
    sed -n 's/^架構模型（N = 8）：每張 \([0-9]*\) 週期.*/\1/p')"
[[ -n "$per_image" ]] || { echo "無法量測：讀不到 npu-run 的每張週期數" >&2; exit 2; }

# 跑一支韌體：輸出存在 $WORK/<名字>.out，結果行（layer／pred／correct）存在 .res，結束碼存在 .rc。
run_fw() {
    local name="$1" elf="$2" mode="$3" rc=0
    "$BX" run "$FW/$elf" --npu-model="$mode" --max-insns "$MAX" > "$WORK/$name.out" 2> "$WORK/$name.err" || rc=$?
    echo "$rc" > "$WORK/$name.rc"
    grep -E '^(layer|pred|correct) ' "$WORK/$name.out" > "$WORK/$name.res" || true
}
stat_of() { sed -n "s/^stats $2 //p" "$WORK/$1.out"; }

for mode in $MODES; do
    for w in poll irq; do
        run_fw "$w-$mode" "npu_demo_$w.elf" "$mode"
        if [[ "$(cat "$WORK/$w-$mode.rc")" == 0 ]] && cmp -s "$WORK/$w-$mode.res" "$WORK/ref.txt"; then
            pass "$w 版（NPU $mode 模型）：每層檢查碼、$COUNT 張的預測都和功能模型相同"
        else
            fail "$w 版（NPU $mode 模型）：結束碼 $(cat "$WORK/$w-$mode.rc")，和標準答案的差別："
            { diff "$WORK/ref.txt" "$WORK/$w-$mode.res" | sed 's/^/    | /' | head -20; } || true
            { sed 's/^/    ! /' "$WORK/$w-$mode.err" | head -5; } || true
        fi
    done
done

# 中斷版真的是靠中斷：每一層進一次 trap；輪詢版一次都沒有。
layers=$(grep -c '^layer ' "$WORK/ref.txt")
if [[ "$(stat_of irq-$TIMED irqs)" == "$((COUNT * layers))" && "$(stat_of poll-$TIMED irqs)" == 0 ]]; then
    pass "中斷版處理了 $((COUNT * layers)) 次中斷（$COUNT 張 × $layers 層），輪詢版 0 次"
else
    fail "中斷次數：中斷版 '$(stat_of irq-$TIMED irqs)'，輪詢版 '$(stat_of poll-$TIMED irqs)'"
fi

# 韌體讀 CYCLES 加總的 NPU 週期 = 架構模型算的每張週期數 × 張數；兩種等法的 NPU 週期一樣。
want=$((per_image * COUNT))
if [[ "$(stat_of poll-$TIMED npu_cycles)" == "$want" && "$(stat_of irq-$TIMED npu_cycles)" == "$want" ]]; then
    pass "韌體加總的 NPU 週期 = $per_image × $COUNT = $want（輪詢版與中斷版相同）"
else
    fail "NPU 週期：輪詢版 '$(stat_of poll-$TIMED npu_cycles)'、中斷版 '$(stat_of irq-$TIMED npu_cycles)'，期待 $want"
fi

# 功能模型固定 16 個週期一層。
if [[ "$TIMED" == rtl ]]; then
    :  # --rtl：沒有跑功能模型
elif [[ "$(stat_of poll-functional npu_cycles)" == "$((16 * COUNT * layers))" ]]; then
    pass "NPU 功能模型時每層 16 週期：加總 $((16 * COUNT * layers))"
else
    fail "功能模型的 NPU 週期 '$(stat_of poll-functional npu_cycles)'，期待 $((16 * COUNT * layers))"
fi

# 不合法的參數：NPU 回報 ERR_SHAPE（4），韌體印出來並以非 0 結束（bitexact run 回傳 1）。
run_fw bad npu_demo_bad.elf $TIMED
if [[ "$(cat "$WORK/bad.rc")" == 1 ]] && grep -q '^npu error 4 (SHAPE) at image 0 layer 0$' "$WORK/bad.out"; then
    pass "錯的 IN_C：韌體印出 npu error 4 (SHAPE)，以非 0 結束"
else
    fail "錯的參數：結束碼 $(cat "$WORK/bad.rc")"; { sed 's/^/    | /' "$WORK/bad.out" | tail -5; } || true
fi

if [[ "$TIMED" == rtl ]]; then  # 後面兩項和 NPU 用哪個模型無關
    # 從核心看出去，RTL 和架構模型分不出來：印的每一個字、走的每一步都一樣多。
    run_fw irq-model npu_demo_irq.elf cycle
    steps() { sed -n 's/.*（\([0-9]*\) 步）.*/\1/p' "$WORK/$1.err"; }
    if [[ -n "$(steps irq-rtl)" && "$(steps irq-rtl)" == "$(steps irq-model)" ]] && cmp -s "$WORK/irq-rtl.out" "$WORK/irq-model.out"; then
        pass "中斷版的輸出與步數（$(steps irq-rtl)）和架構模型完全相同"
    else
        fail "中斷版：RTL $(steps irq-rtl) 步，架構模型 $(steps irq-model) 步，或輸出不同"
    fi
    echo "test_npu_fw --rtl：$PASSED 過、$FAILED 沒過"
    [[ "$FAILED" == 0 ]] && exit 0 || exit 1
fi

# 逾時的時候：bitexact run 另外印出進了幾次中斷，不把中斷當成「出錯的那一次 trap」。
rc=0; "$BX" run "$FW/npu_demo_irq.elf" --max-insns 100000 > /dev/null 2> "$WORK/short.err" || rc=$?
if [[ "$rc" == 1 ]] && grep -qE '^  中斷 [1-9][0-9]* 次' "$WORK/short.err" && ! grep -q 'trap：' "$WORK/short.err"; then
    pass "逾時時印出中斷次數，沒有把中斷當成出錯的 trap"
else
    fail "逾時時的診斷（結束碼 $rc）："; { sed 's/^/    | /' "$WORK/short.err"; } || true
fi

# 純 CPU 的部分（拿掉 NPU）：和 Spike 逐指令相同。
if [[ "$SPIKE" == 1 ]]; then
    if bash "$ROOT/scripts/diff_spike.sh" --bitexact "$BX" --max-insns 5000000 "$FW/npu_demo_cpu.elf" > "$WORK/spike.out" 2>&1; then
        pass "拿掉 NPU 的韌體（純 CPU）和 Spike 逐指令相同"
    else
        fail "純 CPU 的韌體和 Spike 不同："; { sed 's/^/    | /' "$WORK/spike.out" | tail -10; } || true
    fi
fi

echo "test_npu_fw：$PASSED 過、$FAILED 沒過"
[[ "$FAILED" == 0 ]]
