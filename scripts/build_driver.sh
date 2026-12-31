#!/usr/bin/env bash
# scripts/build_driver.sh — 編 NPU 的核心模組 linux/driver/ → bitexact_npu.ko（Step 48）。
#
# 用法：scripts/build_driver.sh [--debug | --check] [--src 目錄] [輸出目錄]     （預設輸出 build/linux-driver，--debug 是 build/linux-driver-debug）
#   --debug  給會抓錯的那一份核心用。模組要配它自己的那一份核心編：設定不同，核心的結構排列就不同。
#   --check  另外跑 sparse（核心的靜態檢查工具，apt 的 sparse）：暫存器、一般程式的位址不能當成普通的指標用。
#            編譯器看不出來，在 QEMU 裡跑也照樣對，換到真的晶片才壞
#   --src    改編別的目錄（測試用：複製一份、故意改壞）
# 用哪一份核心：$BITEXACT_LINUX、$BITEXACT_LINUX_DEBUG，沒設就是 ~/.local/riscv-linux、~/.local/riscv-linux-debug。
#
# 只重編改過的。警告也算錯。結束碼：0 = 編好（最後一行是 .ko 的路徑）、1 = 編不過、2 = 用法錯誤、沒有核心或編譯器。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
usage() { echo "用法：scripts/build_driver.sh [--debug | --check] [--src 目錄] [輸出目錄]" >&2; exit 2; }
KERNEL="${BITEXACT_LINUX:-$HOME/.local/riscv-linux}"
KIND="" CHECK=0 SRC="$ROOT/linux/driver"
while [[ "${1:-}" == --* ]]; do
    case "$1" in
        --debug) KIND=-debug; KERNEL="${BITEXACT_LINUX_DEBUG:-$HOME/.local/riscv-linux-debug}"; shift ;;
        --check) CHECK=1; shift ;;
        --src) [[ $# -ge 2 ]] || usage; SRC="$(realpath -m "$2")"; shift 2 ;;
        *) usage ;;
    esac
done
[[ $# -le 1 ]] || usage
OUT="$(realpath -m "${1:-$ROOT/build/linux-driver$KIND}")"
if [[ ! -f "$KERNEL/linux-dev/Makefile" || ! -f "$KERNEL/.linux-stamp" ]]; then echo "找不到 $KERNEL/linux-dev；先跑 scripts/build_linux.sh${KIND:+ --debug}" >&2; exit 2; fi
if ! command -v riscv64-linux-gnu-gcc > /dev/null; then echo "找不到 riscv64-linux-gnu-gcc；安裝：sudo apt install gcc-riscv64-linux-gnu" >&2; exit 2; fi

if [[ "$CHECK" == 1 ]] && ! command -v sparse > /dev/null; then echo "找不到 sparse；安裝：sudo apt install sparse" >&2; exit 2; fi

# 換了一份核心就從頭編：make 只看檔案的時間，看不出設定換了，會留著照舊設定編的中間檔。
# 只清這支腳本建過的目錄（有 .kernel 的）。
if [[ -f "$OUT/.kernel" ]] && ! cmp -s "$KERNEL/.linux-stamp" "$OUT/.kernel"; then rm -f "$OUT"/*.o "$OUT"/*.ko "$OUT"/.*.cmd "$OUT"/.*.o; fi
mkdir -p "$OUT"
cp "$KERNEL/.linux-stamp" "$OUT/.kernel"
FLAGS=(W=1)
if [[ "$CHECK" == 1 ]]; then
    # apt 的 sparse 不認得核心用的 -march=…_zicsr_zifencei；拿掉不影響它檢查的東西。
    printf '#!/bin/bash\nfor a in "$@"; do [[ "$a" == -march=* ]] || args+=("$a"); done\nexec sparse "${args[@]}"\n' > "$OUT/sparse"
    chmod +x "$OUT/sparse"
    FLAGS+=(C=2 CHECK="$OUT/sparse")  # C=2：沒有要重編的檔案也檢查
fi
# M= 是模組的原始碼，MO= 是輸出：中間檔不會散在原始碼旁邊。標頭永遠用這個 repo 的，--src 給別的目錄時也是。
if ! make -C "$KERNEL/linux-dev" M="$SRC" MO="$OUT" ARCH=riscv CROSS_COMPILE=riscv64-linux-gnu- \
        "${FLAGS[@]}" KCFLAGS="-Werror -I$ROOT/include -I$ROOT/linux/uapi" modules > "$OUT/build.log" 2>&1; then
    grep -E -A 4 'error:|ERROR:|\*\*\*' "$OUT/build.log" >&2 || tail -n 20 "$OUT/build.log" >&2
    exit 1
fi
if [[ "$CHECK" == 1 ]] && grep -E 'warning:|error:' "$OUT/build.log" >&2; then exit 1; fi
echo "$OUT/bitexact_npu.ko"
