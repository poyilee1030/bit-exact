#!/usr/bin/env bash
# tests/test_freertos.sh — Step 37：FreeRTOS 上的兩個工作與一個佇列；出錯的時候說得出原因。
#
# 用法：tests/test_freertos.sh <bitexact 執行檔> <fw 建置目錄（有 rtos_queue_*.elf）> [--no-spike]
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

[[ $# -ge 2 ]] || { echo "用法：tests/test_freertos.sh <bitexact> <fw 建置目錄> [--no-spike]" >&2; exit 2; }
BX="$1"; FW="$2"; SPIKE=1
[[ "${3:-}" == "--no-spike" ]] && SPIKE=0
[[ -x "$BX" ]] || { echo "無法量測：找不到 $BX（先建置）" >&2; exit 2; }
for v in ok stack assert trap; do
    [[ -f "$FW/rtos_queue_$v.elf" ]] || { echo "無法量測：找不到 $FW/rtos_queue_$v.elf（先建置）" >&2; exit 2; }
done
tools=(riscv64-unknown-elf-objdump)
[[ "$SPIKE" == 0 ]] || tools+=(spike)
for t in "${tools[@]}"; do command -v "$t" >/dev/null 2>&1 || { echo "無法量測：找不到 $t" >&2; exit 2; }; done

PASSED=0; FAILED=0
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; FAILED=$((FAILED + 1)); }
run() { # 變體：輸出在 $WORK/<變體>.out，結束碼在 rc
    rc=0; "$BX" run "$FW/rtos_queue_$1.elf" --max-insns 20000000 > "$WORK/$1.out" 2> "$WORK/$1.err" || rc=$?
}

run ok
if [[ "$rc" == 0 ]] && grep -qx 'received 100, out of order 0, sum 5050' "$WORK/ok.out" &&
   grep -qx 'queue was full and empty' "$WORK/ok.out"; then
    pass "100 個數字一個不少、順序正確；佇列滿過也空過"
else
    fail "佇列（結束碼 $rc）：$(cat "$WORK/ok.out")"
fi
if grep -qx 'vTaskDelay(10) took 10 ticks' "$WORK/ok.out"; then pass "vTaskDelay(10) 剛好過 10 個 tick"; else fail "vTaskDelay：$(grep vTaskDelay "$WORK/ok.out")"; fi

# 出錯的版本：說得出原因，而且以非 0 結束。
expect_bad() { # 變體 說明 輸出要符合的樣式
    run "$1"
    if [[ "$rc" == 1 ]] && grep -qE "$3" "$WORK/$1.out" && ! grep -q '^received' "$WORK/$1.out"; then
        pass "$2：$(head -1 "$WORK/$1.out")"
    else
        fail "$2（結束碼 $rc）：$(head -3 "$WORK/$1.out" "$WORK/$1.err")"
    fi
}
expect_bad stack "堆疊用爆" '^STACK OVERFLOW sender$'
expect_bad assert "configASSERT 失敗" '^ASSERT queue\.c:[0-9]+$'
expect_bad trap "讀寫不存在的位址" '^TRAP mcause=7 mepc=0x8[0-9a-f]+ mtval=0x40000000$'

# 只用 RV32IM 與 CSR 指令：反組譯看不懂的會印成 .word／.insn，壓縮指令的編碼只有 4 個十六進位數字。
# 全是 0 的是對齊用的空白，不會執行到。
riscv64-unknown-elf-objdump -d -M no-aliases "$FW/rtos_queue_ok.elf" > "$WORK/dis"
odd="$(awk -F'\t' '/^ *[0-9a-f]+:/ {gsub(/ /, "", $2); if ($2 ~ /^0+$/) next; if (length($2) != 8 || $3 ~ /^(\.|c\.|f|am|lr|sc|d)/ && $3 !~ /^(div|fence)/) print}' "$WORK/dis" | head -3)"
total="$(grep -cE '^ *[0-9a-f]+:' "$WORK/dis")"
if [[ -z "$odd" && "$total" -gt 2000 ]]; then pass "$total 條指令都在 RV32IM 之內"; else fail "有 RV32IM 以外的指令（共 $total 條）：$odd"; fi

if [[ "$SPIKE" == 1 ]]; then
    same=1
    for v in ok stack assert trap; do
        rc=0; timeout 60 spike --isa=rv32im_zicsr_zicntr --priv=m -m0x80000000:0x1000000 "$FW/rtos_queue_$v.elf" > "$WORK/$v.spike" 2> "$WORK/$v.spike.err" || rc=$?
        if [[ ! -s "$WORK/$v.spike" ]]; then
            same=0; fail "$v：Spike 什麼都沒印（結束碼 $rc；124 是逾時）：$(head -2 "$WORK/$v.spike.err")"
        elif ! diff <(grep -v '^stats' "$WORK/$v.out") <(grep -v '^stats' "$WORK/$v.spike") > "$WORK/diff"; then
            same=0; fail "$v：Spike 的輸出不同：$(head -4 "$WORK/diff")"
        fi
    done
    [[ "$same" == 0 ]] || pass "四支程式在 Spike 上的輸出都相同（和時間有關的 stats 行不比）"
fi

echo "$PASSED 個通過、$FAILED 個失敗"
[[ "$FAILED" == 0 ]]
