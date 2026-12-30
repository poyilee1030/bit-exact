#!/usr/bin/env bash
# tests/test_linux_boot.sh — Step 47：在 QEMU 的 virt 板子上開 Linux，跑自己的 init，關機；開不起來時說得出停在哪裡。
#
# 用法：tests/test_linux_boot.sh
# 用哪一份 QEMU、哪一份核心：$BITEXACT_QEMU、$BITEXACT_LINUX（沒設就是 ~/.local/qemu、~/.local/riscv-linux）。
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
RUN="$ROOT/scripts/run_linux.sh"
KERNEL="${BITEXACT_LINUX:-$HOME/.local/riscv-linux}"
[[ -f "$KERNEL/Image" ]] || { echo "無法量測：沒有核心，先跑 scripts/build_linux.sh" >&2; exit 2; }
[[ -x "${BITEXACT_QEMU:-$HOME/.local/qemu}/bin/qemu-system-riscv64" ]] || { echo "無法量測：沒有 QEMU，先跑 scripts/build_qemu.sh" >&2; exit 2; }
command -v riscv64-linux-gnu-gcc > /dev/null || { echo "無法量測：沒有 riscv64-linux-gnu-gcc（apt 的 gcc-riscv64-linux-gnu）" >&2; exit 2; }

PASSED=0; FAILED=0
WORK="$(mktemp -d)"; export TMPDIR="$WORK"  # run_linux.sh 的暫存檔也放這裡：最後找得出哪些 QEMU 是這次開的
trap 'rm -rf "$WORK"' EXIT
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; { cat "$WORK/err"; tail -n 8 "$WORK/out"; } | sed 's/^/    | /'; FAILED=$((FAILED + 1)); }
# expect <說明> <結束碼> <stdout 或 stderr 要有的字> <run_linux.sh 的參數…>
expect() {
    local name="$1" want="$2" pat="$3" rc=0; shift 3
    # 上面再包一層：run_linux.sh 自己的逾時壞掉時，測試還是會結束。
    timeout 90 "$RUN" "$@" < /dev/null > "$WORK/out" 2> "$WORK/err" || rc=$?
    if [[ "$rc" == "$want" ]] && cat "$WORK/out" "$WORK/err" | grep -qE -- "$pat"; then pass "$name"; else fail "$name（結束碼 $rc，應該是 $want；要有「$pat」）"; fi
}
prog() { riscv64-linux-gnu-gcc -static -O1 -o "$WORK/$1" -x c -; }  # 從 stdin 編一支客體的程式

# --- 正常的路 ----------------------------------------------------------------
expect "開機、init 印出那一行、關機" 0 '^init: Linux 6\.18\.[0-9]+ riscv64$'
if ! grep -q 'Linux version' "$WORK/out"; then pass "平常不印核心開機的那一大段"; else fail "平常不印核心開機的那一大段"; fi
expect "--verbose：從 OpenSBI 開始全部都印" 0 'OpenSBI v' --verbose
if grep -q 'Linux version' "$WORK/out" && ! grep -q $'\r' "$WORK/out"; then pass "…也有核心的，而且沒有多餘的 CR"; else fail "…也有核心的，而且沒有多餘的 CR"; fi

prog args <<'C'
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
int main(int argc, char **argv) {
    struct stat s;
    printf("argc=%d", argc);
    for (int i = 1; i < argc; i++) printf(" [%s]", argv[i]);
    printf(" pid=%d null=%d proc=%d sys=%d\n", getpid(), stat("/dev/null", &s) == 0, stat("/proc/self/maps", &s) == 0, stat("/sys/devices", &s) == 0);
    printf("no newline at the end");
    return argc > 3 ? 7 : 0;
}
C
expect "跑一支一般程式：參數原樣傳到，/dev、/proc、/sys 都掛好了" 0 '^argc=3 \[a=b\] \[--x\] pid=[0-9]+ null=1 proc=1 sys=1$' "$WORK/args" a=b --x
expect "29 個參數、一個核心不認得的字：照樣跑對的那一支" 1 '^argc=30 .*\[28\] \[29\] ' --append nosuchflag "$WORK/args" $(seq 29)
expect "程式回傳 7 → 結束碼 1，說出是幾" 1 '結束碼 7' "$WORK/args" 1 2 3
prog minus1 <<<'int main(void) { return -1; }'
expect "程式回傳 -1 → 說是 255，不當成訊號" 1 '結束碼 255' "$WORK/minus1"
prog segv <<<'int main(void) { *(volatile int *)8 = 1; }'
expect "程式被訊號殺掉 → 結束碼 1，說出是哪一個" 1 '訊號 11' "$WORK/segv"

# --- 開不起來：每一種都要在時限內結束，說出停在哪裡 --------------------------------
expect "核心 panic（找不到第一支程式）→ 馬上結束，不等逾時" 1 'QEMU 自己結束了，核心 panic：.*(root|init)' --timeout 20 --append rdinit=/nothing
prog hang <<<'#include <unistd.h>
int main(void) { while (write(1, "going to hang\n", 14) != 14) {} for (;;) {} }'
start=$SECONDS
expect "程式卡住 → 逾時，停在 init 之後" 1 '逾時.*init' --timeout 8 "$WORK/hang"
if [[ $((SECONDS - start)) -le 20 ]] && grep -q 'going to hang' "$WORK/out"; then pass "…在時限內結束，卡住之前印的字都在"; else fail "…在時限內結束（花了 $((SECONDS - start)) 秒），卡住之前印的字都在"; fi
mkdir "$WORK/garbage" && head -c 100000 /dev/zero > "$WORK/garbage/Image"
BITEXACT_LINUX="$WORK/garbage" expect "核心映像是壞的 → 停在 OpenSBI" 1 '停在 OpenSBI' --timeout 5
# 真的 QEMU 不容易剛好停在這些地方：用一支假的，印出開機的前幾行就停住（或自己結束）。
fake() { # <說明> <要說的話> <假的 QEMU 要做的事>
    mkdir -p "$WORK/fake/bin"; printf '#!/bin/sh\n%s\n' "$3" > "$WORK/fake/bin/qemu-system-riscv64"; chmod +x "$WORK/fake/bin/qemu-system-riscv64"
    BITEXACT_QEMU="$WORK/fake" expect "$1" 1 "$2" --timeout 1
}
fake "核心開到一半卡住" '1 秒逾時，停在核心開機的途中' 'echo "OpenSBI v1"; echo "Linux version 6"; exec sleep 9'
fake "QEMU 自己結束，核心一個字都沒有" 'QEMU 自己結束了，停在 OpenSBI 之後' 'echo "OpenSBI v1"'
fake "QEMU 開不起來 → 印出它說的話" '結束碼 3.*什麼都沒有印' 'echo "bad option" >&2; exit 3'
if grep -q 'bad option' "$WORK/err"; then pass "…那句話真的在"; else fail "…那句話真的在"; fi
fake "程式自己印了 result 0、init 說的是 5 → 聽 init 的" '結束碼 5' 'printf "init: Linux\ninit: result 0\n\ninit: result 5\n"'
fake "說了 result 0 才 panic → 沒過" 'panic：Attempted' 'printf "init: Linux\n\ninit: result 0\nKernel panic - not syncing: Attempted to kill init!\n"'
fake "說了 result 0 才逾時（關不了機）→ 沒過" '逾時' 'printf "init: Linux\n\ninit: result 0\n"; exec sleep 9'
if ! pgrep -af "qemu-system-riscv64.*$WORK/" > "$WORK/left"; then pass "沒有殘留的 QEMU"; else cp "$WORK/left" "$WORK/out"; fail "沒有殘留的 QEMU"; fi

# --- 用錯了：不開機就說 --------------------------------------------------------
expect "沒有這支程式 → 2" 2 '讀不到' "$WORK/nothing"
expect "x86 的程式 → 2" 2 '不是 riscv64' /bin/true
expect "參數裡有空白 → 2（核心用空白切開）" 2 '空白' "$WORK/args" "a b"
expect "30 個參數 → 2" 2 '參數太多' "$WORK/args" $(seq 30)
expect "參數太長 → 2（算位元組，不是算字）" 2 '太長' "$WORK/args" "$(printf '字%.0s' $(seq 350))"
BITEXACT_LINUX="$WORK/none" expect "沒有核心 → 2" 2 'build_linux.sh'

echo "test_linux_boot：$PASSED 過、$FAILED 沒過"
[[ "$FAILED" == 0 ]]
