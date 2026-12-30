#!/usr/bin/env bash
# tests/test_qemu_board.sh — Step 44：同一個 ELF，在 QEMU 的 -M bitexact 上和在模擬器上的結果相同（還沒用到 NPU 的程式）。
#
# 用法：tests/test_qemu_board.sh <bitexact 執行檔> <fw 建置目錄>
# 用哪一份 QEMU：$BITEXACT_QEMU，沒設就是 ~/.local/qemu。
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 2 ]] || { echo "用法：tests/test_qemu_board.sh <bitexact> <fw 建置目錄>" >&2; exit 2; }
BX="$1"; FW="$2"; RUN="$ROOT/scripts/run_qemu.sh"
[[ -x "$BX" ]] || { echo "無法量測：找不到 $BX（先建置）" >&2; exit 2; }
[[ -x "${BITEXACT_QEMU:-$HOME/.local/qemu}/bin/qemu-system-riscv32" ]] || { echo "無法量測：沒有 QEMU，先跑 scripts/build_qemu.sh" >&2; exit 2; }
for e in {crc32,sort,matmul}-{O0,O2} two_tasks rtos_queue_{ok,stack,assert,trap}; do
    [[ -f "$FW/$e.elf" ]] || { echo "無法量測：$FW 裡沒有 $e.elf（先建置；FreeRTOS 的要先抓子模組）" >&2; exit 2; }
done

NPU_ELF="$FW/../test/asm/npu_access_width.elf"; export BITEXACT_NPU_LIB="$FW/../libbitexact_npu.so"
[[ -f "$NPU_ELF" && -f "$BITEXACT_NPU_LIB" ]] || { echo "無法量測：找不到 $NPU_ELF 或 $BITEXACT_NPU_LIB（先建置 bitexact_asm、bitexact_npu）" >&2; exit 2; }

PASSED=0; FAILED=0
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; FAILED=$((FAILED + 1)); }

# --- 官方測試 ---------------------------------------------------------------
# 和模擬器不同的，每一支都要有理由；理由過期了（變成相同）也算沒過，表才不會越來越舊。
declare -A DIFFERS=(
    [rv32mi-p-instret_overflow]="QEMU 的 minstret 不是一條一條數的（剛寫進去就讀，得到的不是寫的值）"
)
"$ROOT/scripts/run_riscv_tests.sh" --bitexact "$BX" > "$WORK/bx.txt" || { echo "無法量測：模擬器自己沒過官方測試" >&2; exit 2; }
same=0; odd=""
while read -r elf; do
    n="$(basename "$elf")"
    want=pass; grep -q "^SKIP *$n：" "$WORK/bx.txt" && want=fail  # 模擬器略過的那一支，跑了是失敗
    rc=0; "$RUN" --timeout 10 "$elf" < /dev/null > /dev/null 2>&1 || rc=$?
    got=fail; if [[ "$rc" == 0 ]]; then got=pass; fi
    if [[ "$got" == "$want" && -z "${DIFFERS[$n]:-}" ]]; then same=$((same + 1))
    elif [[ "$got" != "$want" && -n "${DIFFERS[$n]:-}" ]]; then echo "      $n 不同：${DIFFERS[$n]}"
    else odd+=" $n（QEMU $got，模擬器 $want）"; fi
done < "$ROOT/build/riscv-tests/tests.list"
total="$(wc -l < "$ROOT/build/riscv-tests/tests.list")"
if [[ -z "$odd" && "$same" == $((total - ${#DIFFERS[@]})) ]]; then
    pass "官方測試 $total 支：$same 支和模擬器相同，${#DIFFERS[@]} 支不同而且有理由"
else
    fail "官方測試：和預期不同的有$odd"
fi

# --- 韌體：輸出、結束碼都相同；和時間有關的 stats 行不比 ----------------------
# same_as_model <ELF 的名字>：兩邊的輸出在 $WORK/{bx,qemu}.out。
same_as_model() {
    local a=0 b=0
    rm -f "$WORK/diff"  # 上一支的差別不能算到這一支頭上
    "$BX" run "$FW/$1.elf" --max-insns 20000000 > "$WORK/bx.out" 2> "$WORK/bx.err" || a=$?
    "$RUN" --timeout 20 "$FW/$1.elf" < /dev/null > "$WORK/qemu.out" 2> "$WORK/qemu.err" || b=$?
    [[ -s "$WORK/qemu.out" && "$a" == "$b" ]] && diff <(grep -v '^stats' "$WORK/bx.out") <(grep -v '^stats' "$WORK/qemu.out") > "$WORK/diff" && return 0
    echo "    | $1：結束碼 模擬器 $a、QEMU $b；$(head -3 "$WORK/qemu.err")"
    head -6 "$WORK/diff" 2>/dev/null | sed 's/^/    | /'
    return 1
}
ok=1
for app in crc32 sort matmul; do
    "$FW/host_$app" > "$WORK/host.out" || { echo "無法量測：host_$app 失敗" >&2; exit 2; }
    for opt in O0 O2; do
        same_as_model "$app-$opt" && cmp "$WORK/host.out" "$WORK/qemu.out" || ok=0
    done
done
if [[ "$ok" == 1 ]]; then pass "3 支 C 程式各兩種最佳化：QEMU == 模擬器 == x86"; else fail "C 程式的輸出不同"; fi

if same_as_model two_tasks && [[ "$(sed -n 's/^stats switches //p' "$WORK/qemu.out")" -gt 0 ]]; then
    pass "兩個工作輪流：計時器的中斷換了 $(sed -n 's/^stats switches //p' "$WORK/qemu.out") 次工作，暫存器都沒變"
else
    fail "two_tasks"
fi
ok=1; for v in ok stack assert trap; do same_as_model "rtos_queue_$v" || ok=0; done
if [[ "$ok" == 1 ]]; then pass "FreeRTOS 四支（一支正常、三支故意出錯）：輸出與結束碼都相同"; else fail "FreeRTOS"; fi

# --- 給錯東西：說出原因、結束碼 2（和 bitexact run 相同）----------------------------------------------
refuses() { # 說明 檔案 訊息要有的字
    local rc=0
    "$RUN" --timeout 5 "$2" < /dev/null > /dev/null 2> "$WORK/err" || rc=$?
    if [[ "$rc" == 2 ]] && grep -q "$3" "$WORK/err"; then pass "$1：$(sed 's/^qemu-system-riscv32: //; s,/[^ ]*/,,' "$WORK/err" | head -1)"; else
        fail "$1（結束碼 $rc）：$(head -2 "$WORK/err")"; fi
}
riscv64-unknown-elf-objcopy --strip-symbol=tohost "$FW/crc32-O2.elf" "$WORK/nosym.elf"
# NPU 的存取錯誤（Step 45）：test_npu_c_api.cpp 在模擬器上跑同一支。
rc=0; "$RUN" --timeout 10 "$NPU_ELF" < /dev/null 2> "$WORK/err" || rc=$?
if [[ "$rc" == 0 ]]; then pass "對 NPU 讀寫 1、2 個位元組：核心收到 mcause 5、7，暫存器不變"; else
    fail "NPU 的存取寬度（結束碼 $rc）：$(head -2 "$WORK/err")"; fi

# 模型的問題都是 2，不能看起來像韌體沒過（1）。壞掉的模型：第一次讀寫就回傳 BROKEN，韌體接著會寫 tohost 說失敗。
refuses_model() { BITEXACT_NPU_LIB="$2" refuses "$1" "$NPU_ELF" "$3"; }
refuses_model "沒有這個函式庫" "$WORK/no,such.so" "no,such.so"
cc -shared -fPIC -I "$ROOT/include" -x c - -o "$WORK/broken.so" <<'C'
#include "bitexact/npu/c_api.h"
static bx_npu *create(uint32_t a, uint32_t b, bx_npu_dma c, void *d) { return (bx_npu *)&create; }
static int rd(bx_npu *n, uint32_t o, unsigned s, uint32_t *v) { return BX_NPU_BROKEN; }
static int wr(bx_npu *n, uint32_t o, unsigned s, uint32_t v) { return BX_NPU_BROKEN; }
static int irq(const bx_npu *n) { return 0; }
static uint64_t left(const bx_npu *n) { return 0; }
static int ok(bx_npu *n) { return BX_NPU_OK; }
static const char *why(const bx_npu *n) { return "made to fail"; }
static const bx_npu_api api = {BX_NPU_API_VERSION, create, 0, rd, wr, irq, left, ok, ok, why};
const bx_npu_api *bx_npu_get_api(void) { return &api; }
C
# 只「請求」關機的寫法，12 次裡有 1 次是韌體的結束碼先到：多跑幾次才看得到。
again=0; for _ in {1..40}; do BITEXACT_NPU_LIB="$WORK/broken.so" "$RUN" --timeout 5 "$NPU_ELF" < /dev/null > /dev/null 2>&1 || [[ $? != 2 ]] || again=$((again + 1)); done
if [[ "$again" == 40 ]]; then refuses_model "模型自己壞了" "$WORK/broken.so" "the model failed: made to fail"; else fail "模型自己壞了：40 次裡有 $((40 - again)) 次的結束碼不是 2"; fi

refuses "沒有 tohost 符號" "$WORK/nosym.elf" "no 'tohost' symbol"
echo "not an elf" > "$WORK/text.elf"
refuses "不是 ELF" "$WORK/text.elf" "not a 32-bit RISC-V ELF"
printf '.globl _start, tohost\n_start: li t0, 1\n la t1, tohost\n sw t0, 0(t1)\n1: j 1b\n.section .tohost,"aw"\ntohost: .dword 0\n' > "$WORK/rv64.S"
riscv64-unknown-elf-gcc -march=rv64im -mabi=lp64 -mcmodel=medany -nostdlib -T "$ROOT/fw/link.ld" -Wl,--no-warn-rwx-segments -o "$WORK/rv64.elf" "$WORK/rv64.S"
refuses "64 位元的 ELF" "$WORK/rv64.elf" "not a 32-bit RISC-V ELF"
refuses "沒有這個檔案" "$WORK/missing.elf" "missing.elf"
riscv64-unknown-elf-objcopy --change-section-address '.text+0x2000000' "$FW/crc32-O2.elf" "$WORK/far.elf" 2>/dev/null
refuses "程式不在 RAM 裡" "$WORK/far.elf" "outside RAM"
printf '.globl _start\n_start: j _start\n.section .tohost,"aw"\n.globl tohost\ntohost: .dword 0\n' > "$WORK/loop.S"
riscv64-unknown-elf-gcc -march=rv32im -mabi=ilp32 -nostdlib -T "$ROOT/fw/link.ld" -Wl,--no-warn-rwx-segments -Wl,-e_start -o "$WORK/loop.elf" "$WORK/loop.S"
rc=0; "$RUN" --timeout 1 "$WORK/loop.elf" < /dev/null 2> "$WORK/err" || rc=$?
if [[ "$rc" == 1 ]] && grep -q '^TIMEOUT' "$WORK/err"; then pass "不會結束的程式：時間到就停下來"; else fail "逾時（結束碼 $rc）：$(head -2 "$WORK/err")"; fi

# 使用者是在終端機打這一行的，不像上面都把 stdin 接到 /dev/null：QEMU 會去設定終端機，在背景就會被系統停住。
rc=0; script -qec "$RUN --timeout 10 $FW/crc32-O2.elf" /dev/null < /dev/null > "$WORK/tty.out" 2>&1 || rc=$?
if [[ "$rc" == 0 ]] && grep -q 0xcbf43926 "$WORK/tty.out"; then pass "在終端機裡跑，一樣印得出來、會結束"; else
    fail "在終端機裡跑（結束碼 $rc）：$(head -2 "$WORK/tty.out")"; fi

# --- 重設：核心回到入口，RAM 裡的程式也重新載入 --------------------------------
# 程式印一個字，把 .data 裡的字改掉，然後空轉。每重設一次就要再印一次「A」。
cat > "$WORK/once.S" <<'S'
.globl _start
_start: la t0, letter
        lw t1, 0(t0)
        li t2, 0x10000000
        sb t1, 0(t2)
        li t1, 'B'
        sw t1, 0(t0)
1:      j 1b
.section .tohost,"aw"
.globl tohost
tohost: .dword 0
.data
letter: .word 'A'
S
riscv64-unknown-elf-gcc -march=rv32im -mabi=ilp32 -nostdlib -T "$ROOT/fw/link.ld" -Wl,--no-warn-rwx-segments -o "$WORK/once.elf" "$WORK/once.S"
: > "$WORK/serial"
printed() { for _ in $(seq 100); do [[ "$(wc -c < "$WORK/serial")" -ge "$1" ]] && return 0; sleep 0.05; done; return 0; }
{ printed 1; echo system_reset; printed 2; echo system_reset; printed 3; echo quit; } |
    timeout 30 "${BITEXACT_QEMU:-$HOME/.local/qemu}/bin/qemu-system-riscv32" -M bitexact -bios "$WORK/once.elf" -nodefaults \
        -display none -monitor stdio -serial "file:$WORK/serial" > /dev/null 2> "$WORK/err" || true
if [[ "$(cat "$WORK/serial")" == AAA ]]; then pass "重設兩次：每次都從頭開始，改過的資料也還原"; else
    fail "重設：印出「$(cat "$WORK/serial")」，應該是 AAA；$(head -2 "$WORK/err")"; fi

echo "test_qemu_board：$PASSED 過、$FAILED 沒過"
[[ "$FAILED" == 0 ]]
