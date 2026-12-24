#!/usr/bin/env bash
# tests/test_minirtos.sh — Step 36：兩個工作輪流跑，換工作的點落在哪裡都不會弄壞暫存器。
#
# 用法：tests/test_minirtos.sh <bitexact 執行檔> <fw 建置目錄（有 two_tasks.elf）> [--no-spike]
# 也會拿 switch.S 少存一個暫存器的版本重建（每個暫存器各一次），韌體要說得出是哪一個。
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -ge 2 ]] || { echo "用法：tests/test_minirtos.sh <bitexact> <fw 建置目錄> [--no-spike]" >&2; exit 2; }
BX="$1"; ELF="$2/two_tasks.elf"; SPIKE=1
[[ "${3:-}" == "--no-spike" ]] && SPIKE=0
[[ -x "$BX" && -f "$ELF" ]] || { echo "無法量測：找不到 $BX 或 $ELF（先建置）" >&2; exit 2; }
tools=(riscv64-unknown-elf-gcc riscv64-unknown-elf-nm riscv64-unknown-elf-objdump)
[[ "$SPIKE" == 0 ]] || tools+=(spike)
for t in "${tools[@]}"; do command -v "$t" >/dev/null 2>&1 || { echo "無法量測：找不到 $t" >&2; exit 2; }; done

PASSED=0; FAILED=0
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; FAILED=$((FAILED + 1)); }
stat_of() { sed -n "s/^stats $1 //p" "$WORK/model.out"; }

rc=0; "$BX" run "$ELF" --max-insns 20000000 --trace "$WORK/trace" > "$WORK/model.out" 2> "$WORK/model.err" || rc=$?
if [[ "$rc" == 0 ]] && grep -qx 'registers ok' "$WORK/model.out"; then
    pass "時間片 100 到 200 步：每次換工作之後，31 個暫存器都沒變"
else
    fail "韌體沒有通過（結束碼 $rc）：$(grep -v '^stats' "$WORK/model.out" | head -3) $(head -2 "$WORK/model.err")"
fi

letters="$(stat_of letters)"
if [[ "$(tr -d B <<<"$letters" | wc -c)" == 41 && "$(tr -d A <<<"$letters" | wc -c)" == 41 && "$letters" =~ A+B+A+B+ ]]; then
    pass "兩個工作輪流有進度：$letters"
else
    fail "字母不對：$letters"
fi

# 換工作的點：switch.S 讀 mepc 的那一條（csrr t0, mepc）把被打斷的位置寫進 x5。
# reg_loop 的迴圈（29 個 +1、1 個 -1、1 個分支）每一條都要被打斷過，才算「落在任何指令上」。
sym() { riscv64-unknown-elf-nm "$ELF" | awk -v s="$1" '$3 == s {print $1}'; }
loop="$(riscv64-unknown-elf-objdump -d --start-address="0x$(sym reg_loop)" "$ELF" |
    awk '$3 == "bnez" && !done {split($4, a, ","); print a[2], $1; done = 1}')"
read -r first last <<<"$loop"; last="${last%:}"
{ grep -F '(0x341022f3)' "$WORK/trace" || true; } | awk '{print $7}' | sort -u > "$WORK/points"
hit="$(awk -v a="0x$first" -v b="0x$last" '$1 >= a && $1 <= b' "$WORK/points" | wc -l)"
want=$(( (0x$last - 0x$first) / 4 + 1 ))
if [[ "$hit" == "$want" && "$want" == 31 ]]; then
    pass "迴圈的 $want 條指令，每一條都被打斷過"
else
    fail "迴圈有 $want 條指令，只有 $hit 條被打斷過"
fi

unsafe="$(stat_of unsafe)"
if [[ "$unsafe" -lt 4000 ]] && grep -qx 'safe 4000' "$WORK/model.out"; then
    pass "共用的計數器：不保護剩 $unsafe，關中斷保護是 4000"
else
    fail "共用的計數器：不保護 $unsafe（應該要少於 4000）、$(grep '^safe' "$WORK/model.out")"
fi

if [[ "$SPIKE" == 1 ]]; then
    rc=0; timeout 60 spike --isa=rv32im_zicsr_zicntr --priv=m -m0x80000000:0x1000000 "$ELF" > "$WORK/spike.out" 2> "$WORK/spike.err" || rc=$?
    if [[ "$rc" == 0 ]] && diff <(grep -v '^stats' "$WORK/model.out") <(grep -v '^stats' "$WORK/spike.out") > "$WORK/diff"; then
        pass "Spike 的輸出相同（和時間有關的 stats 行不比；Spike 換了 $(sed -n 's/^stats switches //p' "$WORK/spike.out") 次）"
    else
        fail "Spike 的輸出不同（結束碼 $rc）：$(head -5 "$WORK/diff")"
    fi
fi

# 突變：switch.S 少存一個暫存器。建置參數和 fw/CMakeLists.txt 相同。
# gp（x3）存了又立刻重設，少存只會讓使用 gp 的工作壞掉，一樣要抓到。
missed=""
for r in 1 $(seq 3 31); do
    grep -vE "^ *sw +x$r, " "$ROOT/fw/minirtos/switch.S" > "$WORK/switch.S"
    [[ "$(diff "$ROOT/fw/minirtos/switch.S" "$WORK/switch.S" | grep -c '^<')" == 1 ]] || { fail "突變 x$r：switch.S 裡找不到存 x$r 的那一行"; continue; }
    riscv64-unknown-elf-gcc -march=rv32im_zicsr -mabi=ilp32 -O2 -ffreestanding -nostdlib -nostartfiles \
        -fno-tree-loop-distribute-patterns -Wl,--no-warn-rwx-segments -I"$ROOT/fw/lib" -I"$ROOT/fw/minirtos" \
        -T "$ROOT/fw/link.ld" -o "$WORK/m.elf" "$ROOT"/fw/{crt0.S,lib/print.c,lib/rv_console.c,apps/two_tasks.c,apps/reg_task.S,minirtos/sched.c} \
        "$WORK/switch.S" -lgcc || { echo "無法量測：突變版建置失敗" >&2; exit 2; }
    rc=0; "$BX" run "$WORK/m.elf" --max-insns 20000000 > "$WORK/m.out" 2> /dev/null || rc=$?
    named="$(sed -n 's/^bad \(x[0-9]*\) .*/\1/p' "$WORK/m.out" | sort -u | tr '\n' ' ')"
    [[ "$rc" == 1 && "$named" == "x$r " ]] || missed+=" x$r（結束碼 $rc，說是「$named」）"
done
if [[ -z "$missed" ]]; then pass "少存任何一個暫存器（30 種），都說得出是哪一個"; else fail "沒有指對：$missed"; fi

echo "$PASSED 個通過、$FAILED 個失敗"
[[ "$FAILED" == 0 ]]
