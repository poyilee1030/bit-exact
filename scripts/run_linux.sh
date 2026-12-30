#!/usr/bin/env bash
# scripts/run_linux.sh — 在 QEMU 的 virt 板子上開 Linux，跑一支 riscv64 的程式，關機（Step 47）。
#
# 用法：scripts/run_linux.sh [--timeout 秒] [--verbose] [--append "核心參數"] [程式 [參數…]]
#   程式是這台機器上的檔案，靜態連結的 riscv64 執行檔；會放進 initramfs 的 /bin。沒給就只開機、關機。
#   印出 init 開始之後的輸出；--verbose 從 OpenSBI 開始全部都印。
#   例：riscv64-linux-gnu-gcc -static hello.c -o hello && scripts/run_linux.sh ./hello
# 用哪一份 QEMU、哪一份核心：$BITEXACT_QEMU、$BITEXACT_LINUX，沒設就是 ~/.local/qemu、~/.local/riscv-linux。
#
# 結束碼：0 = 開機、程式結束碼 0、關機；1 = 程式沒過，或者中途停住（會說停在哪裡）；2 = 用法錯誤、缺工具或核心。
set -euo pipefail

usage() { echo "用法：scripts/run_linux.sh [--timeout 秒] [--verbose] [--append \"核心參數\"] [程式 [參數…]]" >&2; exit 2; }
die() { echo "run_linux：$1" >&2; exit 2; }
LIMIT=60 VERBOSE=0 APPEND=""
while [[ "${1:-}" == --* ]]; do
    case "$1" in
        --timeout) [[ $# -ge 2 && "$2" =~ ^[1-9][0-9]*$ ]] || usage; LIMIT="$2"; shift 2 ;;
        --verbose) VERBOSE=1; shift ;;
        --append) [[ $# -ge 2 ]] || usage; APPEND=" $2"; shift 2 ;;
        *) usage ;;
    esac
done

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU="${BITEXACT_QEMU:-$HOME/.local/qemu}/bin/qemu-system-riscv64"
IMAGE="${BITEXACT_LINUX:-$HOME/.local/riscv-linux}/Image"
CC=riscv64-linux-gnu-gcc
[[ -x "$QEMU" ]] || die "找不到 $QEMU；先跑 scripts/build_qemu.sh"
[[ -f "$IMAGE" ]] || die "找不到 $IMAGE；先跑 scripts/build_linux.sh"
command -v "$CC" > /dev/null || die "找不到 $CC；安裝：sudo apt install gcc-riscv64-linux-gnu"

WORK="$(mktemp -d -t bitexact-linux.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT
FILES=("/init=$WORK/init")
INIT_ARGS=""
if [[ $# -gt 0 ]]; then
    [[ -r "$1" && -f "$1" ]] || die "讀不到 $1"
    # ELF 檔頭：第 5 個位元組 2 是 64 位元，第 19、20 個是機器的種類（RISC-V 是 243 = 0xF3）
    [[ "$(od -An -tx1 -N20 "$1" | tr -d ' \n')" == 7f454c4602*f300 ]] || die "$1 不是 riscv64 的執行檔"
    name="/bin/$(basename "$1")"
    FILES+=("$name=$1"); shift
    # 核心命令列「--」之後的交給 init 當參數，用空白切開；最多 32 個（CONFIG_INIT_ENV_ARG_LIMIT），init 自己與 --run、程式也算。
    [[ $# -le 29 ]] || die "參數太多：最多 29 個"
    INIT_ARGS=" --run"
    for a in "$name" "$@"; do
        [[ -n "$a" && "$a" != *[[:space:]\"]* ]] || die "參數「$a」是空的，或有空白、引號：核心命令列用空白切開參數，傳不進去"
        INIT_ARGS+=" $a"
    done
fi
CMDLINE="console=ttyS0$APPEND${INIT_ARGS:+ --$INIT_ARGS}"
[[ "$(printf %s "$CMDLINE" | wc -c)" -lt 1024 ]] || die "參數太長：核心命令列最多 1023 個位元組"

"$CC" -static -O2 -Wall -Wextra -Werror -o "$WORK/init" "$ROOT/linux/init/init.c" || die "init.c 編不過"
python3 "$ROOT/scripts/make_initramfs.py" "$WORK/initramfs" "${FILES[@]}" || exit 2

# 先存成完整的 log，同時把該印的印出來。UART 的一行結尾是 CR LF，把 CR 拿掉。
SHOW='/^init: /,$p'
if [[ "$VERBOSE" == 1 ]]; then SHOW=p; fi
rc=0
# -no-reboot：核心 panic 之後會重開，這裡變成結束。--foreground 的理由同 scripts/run_qemu.sh。
{ timeout --foreground -k 5 "$LIMIT" "$QEMU" -M virt -m 128M -nodefaults -display none -serial stdio -no-reboot \
    -kernel "$IMAGE" -initrd "$WORK/initramfs" -append "$CMDLINE" < /dev/null 2> "$WORK/qemu.err" || echo "$?" > "$WORK/rc"; } |
    sed -u 's/\r//g' | tee "$WORK/log" | sed -u -n "$SHOW"
if [[ -f "$WORK/rc" ]]; then rc="$(cat "$WORK/rc")"; fi

# QEMU 正常關機與核心 panic 的結束碼都是 0：有沒有過，只能看 init 印的最後那一行。
result="$(sed -n 's/^init: result \([0-9]*\)$/\1/p' "$WORK/log" | tail -n 1)"
# 說了 result 之後才 panic 也不算過：那一行只說程式跑完了，沒說核心還好好的。
panic="$(sed -n 's/.*Kernel panic - not syncing: //p' "$WORK/log" | head -n 1)"
if [[ "$rc" == 0 && "$result" == 0 && -z "$panic" ]]; then exit 0; fi
{
    if [[ -n "$result" && "$rc" == 0 && -z "$panic" ]]; then
        if [[ "$result" -gt 128 && "$result" -le 192 ]]; then echo "run_linux：程式被訊號 $((result - 128)) 殺掉"; else echo "run_linux：程式的結束碼 $result"; fi
        exit 1
    fi
    if [[ "$rc" == 124 || "$rc" == 137 ]]; then why="$LIMIT 秒逾時"; elif [[ "$rc" != 0 ]]; then why="QEMU 的結束碼 $rc"; else why="QEMU 自己結束了"; fi
    if [[ -n "$panic" ]]; then where="核心 panic：$panic"
    elif grep -q '^init: ' "$WORK/log"; then where="停在 init 開始之後"
    elif grep -q 'Linux version' "$WORK/log"; then where="停在核心開機的途中，init 還沒開始"
    elif grep -q 'OpenSBI' "$WORK/log"; then where="停在 OpenSBI 之後：核心什麼都沒有印（映像不對，或看不到序列埠）"
    else where="QEMU 什麼都沒有印"; fi
    echo "run_linux：$why，$where。最後幾行："
    tail -n 15 "$WORK/log" | sed 's/^/    | /'
    head -n 3 "$WORK/qemu.err" | sed 's/^/    ! /'
} >&2
exit 1
