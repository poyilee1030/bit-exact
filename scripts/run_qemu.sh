#!/usr/bin/env bash
# scripts/run_qemu.sh — 在 QEMU 的 -M bitexact 上跑一支韌體（Step 44）。和 bitexact run <elf> 對應：同一個 ELF、同樣的結束碼。
#
# 用法：scripts/run_qemu.sh [--timeout 秒] <elf> [給 QEMU 的其他參數…]
#   韌體寫到 console 的字印到 stdout；QEMU 自己的話印到 stderr。QEMU 不數指令，所以上限是秒數（預設 60，0 是不限）。
#   例：scripts/run_qemu.sh build/dev/fw/crc32-O2.elf
#       scripts/run_qemu.sh --timeout 0 build/dev/fw/crc32-O2.elf -s -S      （等 GDB 接上 1234 埠再開始）
# NPU 的模型（Step 45）：$BITEXACT_NPU_LIB，沒設就找 build/ 底下的 libbitexact_npu.so。
#   都沒有就開一塊沒有 NPU 的板子，並且說一聲。
# 用哪一份 QEMU：$BITEXACT_QEMU，沒設就是 ~/.local/qemu（scripts/build_qemu.sh 裝的地方）。
#
# 結束碼：0 = 通過、1 = 韌體回報失敗或逾時、2 = 載不進來、用法錯誤或沒有 QEMU。
set -euo pipefail

usage() { echo "用法：scripts/run_qemu.sh [--timeout 秒] <elf> [給 QEMU 的其他參數…]" >&2; exit 2; }
LIMIT=60
if [[ "${1:-}" == --timeout ]]; then [[ $# -ge 2 && "$2" =~ ^[0-9]+$ ]] || usage; LIMIT="$2"; shift 2; fi
[[ $# -ge 1 && "$1" != -* ]] || usage
ELF="$1"; shift
QEMU="${BITEXACT_QEMU:-$HOME/.local/qemu}/bin/qemu-system-riscv32"
[[ -x "$QEMU" ]] || { echo "找不到 $QEMU；先跑 scripts/build_qemu.sh" >&2; exit 2; }

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LIB="${BITEXACT_NPU_LIB:-}"
for d in regress-qemu dev rel; do
    if [[ -z "$LIB" && -f "$ROOT/build/$d/libbitexact_npu.so" ]]; then LIB="$ROOT/build/$d/libbitexact_npu.so"; fi
done
[[ -n "$LIB" ]] || echo "（找不到 libbitexact_npu.so，這塊板子沒有 NPU；先建置，或設 BITEXACT_NPU_LIB）" >&2

rc=0
# -nodefaults：板子上只有我們放的東西。-serial stdio：UART 接到這個終端機。
# --foreground：不加的話 timeout 會把 QEMU 放到背景，它一設定終端機就被系統停住，看起來像韌體不會結束。
timeout --foreground "$LIMIT" "$QEMU" -M "bitexact${LIB:+,npu-lib=$LIB}" -bios "$ELF" -nodefaults -display none -serial stdio "$@" || rc=$?
if [[ "$rc" == 124 ]]; then echo "TIMEOUT  $ELF（$LIMIT 秒沒有寫 tohost）" >&2; exit 1; fi
exit "$rc"
