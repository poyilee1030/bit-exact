#!/usr/bin/env bash
# tests/test_qemu_npu_fw.sh — Step 46：用到 NPU 的六支韌體，一個位元組都不改，在 QEMU 裡跑出一樣的答案。
#
# 用法：tests/test_qemu_npu_fw.sh <bitexact 執行檔> <fw 建置目錄> <libbitexact_npu.so>
# 和兩邊比：
#   NumPy（npu_fw_reference.py --numpy）  沒有共用程式，模型本身算錯時看得出來
#   模擬器（bitexact run）                 同一份模型，兩個平台印的每一行都要相同（和核心的時間有關的 stats 除外）
# 用哪一份 QEMU：$BITEXACT_QEMU，沒設就是 ~/.local/qemu。
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 3 ]] || { echo "用法：tests/test_qemu_npu_fw.sh <bitexact> <fw 建置目錄> <libbitexact_npu.so>" >&2; exit 2; }
BX="$1"; FW="$2"; export BITEXACT_NPU_LIB="$3"
[[ -x "$BX" && -f "$BITEXACT_NPU_LIB" ]] || { echo "無法量測：找不到 $BX 或 $BITEXACT_NPU_LIB（先建置）" >&2; exit 2; }
[[ -x "${BITEXACT_QEMU:-$HOME/.local/qemu}/bin/qemu-system-riscv32" ]] || { echo "無法量測：沒有 QEMU，先跑 scripts/build_qemu.sh" >&2; exit 2; }
for e in npu_demo_{poll,irq,bad} npu_rtos_{bg,idle,noirq}; do
    [[ -f "$FW/$e.elf" ]] || { echo "無法量測：$FW 裡沒有 $e.elf（先建置；FreeRTOS 的要先抓子模組）" >&2; exit 2; }
done

PASSED=0; FAILED=0
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; FAILED=$((FAILED + 1)); if [[ -s "$WORK/why" ]]; then sed 's/^/    | /' "$WORK/why" | head -10; fi; : > "$WORK/why"; }
: > "$WORK/why"
python3 "$ROOT/scripts/npu_fw_reference.py" --numpy --count 100 > "$WORK/ref.txt" || { echo "無法量測：NumPy 的標準答案算不出來" >&2; exit 2; }

# run <ELF 的名字>：兩邊各跑一次，輸出是 $WORK/<名字>.{qemu,bx}，結束碼是 .rc 結尾。
run() {
    local a=0 b=0
    "$BX" run "$FW/$1.elf" --npu-model=cycle --max-insns 30000000 > "$WORK/$1.bx" 2> /dev/null || a=$?
    "$ROOT/scripts/run_qemu.sh" --timeout 60 "$FW/$1.elf" < /dev/null > "$WORK/$1.qemu" 2> "$WORK/$1.err" || b=$?
    echo "$a" > "$WORK/$1.bx.rc"; echo "$b" > "$WORK/$1.qemu.rc"
}
stat_of() { sed -n "s/^stats $2 //p" "$WORK/$1"; }
answers() { grep -E '^(layer|pred|correct) ' "$1" || true; }
# different <左邊的名字> <左> <右>：真的不同（回傳 0）時，把第一處與整份差別寫進 why；相同回傳 1。
different() {
    diff "$2" "$3" > "$WORK/diff" && return 1
    { echo "第一處不同：$1「$(sed -n 's/^< //p' "$WORK/diff" | head -1)」、QEMU「$(sed -n 's/^> //p' "$WORK/diff" | head -1)」"; cat "$WORK/diff"; } > "$WORK/why"
}
same_as_numpy() {
    answers "$WORK/$1.qemu" > "$WORK/got"
    if different NumPy "$WORK/ref.txt" "$WORK/got"; then head -3 "$WORK/$1.err" >> "$WORK/why"; return 1; fi
}
# 核心走了幾條指令、工作切換的時刻和平台的快慢有關，不比；NPU 自己的週期與中斷次數要比。
same_as_model() {
    local core='^stats (core_instret|infer|print|background|idle|rounds) '
    [[ "$(cat "$WORK/$1.bx.rc")" == "$(cat "$WORK/$1.qemu.rc")" ]] || { echo "結束碼：模擬器 $(cat "$WORK/$1.bx.rc")、QEMU $(cat "$WORK/$1.qemu.rc")；$(head -3 "$WORK/$1.err")" > "$WORK/why"; return 1; }
    grep -vE "$core" "$WORK/$1.bx" > "$WORK/a" || true
    grep -vE "$core" "$WORK/$1.qemu" > "$WORK/b" || true
    [[ -s "$WORK/a" ]] || { echo "模擬器什麼都沒印" > "$WORK/why"; return 1; }
    ! different 模擬器 "$WORK/a" "$WORK/b"
}

for pair in "npu_demo_poll 輪詢版" "npu_demo_irq 中斷版" "npu_rtos_bg FreeRTOS＋背景工作" "npu_rtos_idle FreeRTOS、沒有背景工作"; do
    e="${pair%% *}"; run "$e"
    if same_as_numpy "$e"; then pass "${pair#* }：100 張的每層檢查碼與預測，和 NumPy 相同"; else fail "${pair#* }：和 NumPy 不同"; fi
    if same_as_model "$e"; then pass "${pair#* }：和模擬器印的相同（NPU $(stat_of "$e.qemu" npu_cycles) 個週期）"; else fail "${pair#* }：和模擬器不同"; fi
done
if [[ "$(stat_of npu_demo_irq.qemu irqs)" == 700 && "$(stat_of npu_demo_poll.qemu irqs)" == 0 ]]; then
    pass "中斷版進了 700 次中斷（100 張 × 7 層），輪詢版 0 次"
else
    fail "中斷次數：中斷版 '$(stat_of npu_demo_irq.qemu irqs)'、輪詢版 '$(stat_of npu_demo_poll.qemu irqs)'"
fi

run npu_demo_bad
if same_as_model npu_demo_bad && grep -qx 'npu error 4 (SHAPE) at image 0 layer 0' "$WORK/npu_demo_bad.qemu"; then
    pass "錯的 IN_C：韌體印出 npu error 4 (SHAPE)，以非 0 結束，和模擬器相同"
else
    fail "錯的 IN_C"
fi
run npu_rtos_noirq
if same_as_model npu_rtos_noirq && grep -q '(TIMEOUT) at image 0 layer 0' "$WORK/npu_rtos_noirq.qemu"; then
    pass "NPU 的中斷沒開：韌體逾時，和模擬器相同"
else
    fail "NPU 的中斷沒開"
fi

# -icount：QEMU 平常不數指令，時間跟著真的時鐘走。這樣設定是「一條指令 1 奈秒、NPU 一個週期 1 奈秒」，
# 就是規格第 10 節的對齊方式：每次跑都一樣，核心的指令數也能和模擬器比。
ICOUNT=(-icount shift=0,sleep=off -global bitexact-npu.ns-per-cycle=1)
extra() { # <ELF 的名字> → QEMU 比模擬器多幾條指令；算不出來就把原因寫進 why、印「?」
    local i a b
    for i in 1 2; do
        "$ROOT/scripts/run_qemu.sh" --timeout 60 "$FW/$1.elf" "${ICOUNT[@]}" < /dev/null > "$WORK/$1.ic$i" 2> "$WORK/err" ||
            { { echo "$1 -icount：結束碼 $?"; head -3 "$WORK/err"; } >> "$WORK/why"; echo '?'; return; }
    done
    cmp -s "$WORK/$1.ic1" "$WORK/$1.ic2" || { echo "$1 -icount：兩次跑的輸出不同" >> "$WORK/why"; echo '?'; return; }
    a="$(stat_of "$1.ic1" core_instret)"; b="$(stat_of "$1.bx" core_instret)"
    [[ "$a" =~ ^[0-9]+$ && "$b" =~ ^[0-9]+$ ]] || { echo "$1：沒有印 core_instret（QEMU '$a'、模擬器 '$b'）" >> "$WORK/why"; echo '?'; return; }
    echo $((a - b))
}
irq="$(extra npu_demo_irq)"; poll="$(extra npu_demo_poll)"
# 多的 1 條：QEMU 把「把 minstret 清成 0」的那條指令自己也算進去。
# 輪詢版另外多幾圈（一圈 3 條）：QEMU 的定時器在指令做完之後才響，剛好在第 T 條指令讀 STATUS 的那幾層要多看一次。
if [[ "$irq" == 1 && "$poll" =~ ^[0-9]+$ && "$poll" -ge 1 && $(((poll - 1) % 3)) == 0 && "$poll" -le 2101 ]]; then
    pass "-icount：兩次跑的輸出完全相同；指令數比模擬器多，中斷版 $irq 條、輪詢版 $poll 條，都有理由"
else
    fail "-icount 的指令數：中斷版多 '$irq'（應該是 1），輪詢版多 '$poll'（應該是 1 加上 3 的倍數）"
fi

echo "test_qemu_npu_fw：$PASSED 過、$FAILED 沒過"
[[ "$FAILED" == 0 ]]
