#!/usr/bin/env bash
# tests/test_shrunk.sh — 以前抓到過的錯，縮短後的程式（test/asm/shrunk/）每一支都要和 Spike 逐條相同（Step 30）。
#
# 用法：tests/test_shrunk.sh <bitexact>
# 隨機測試每次換種子，不保證再碰到同一個錯；縮短後的程式只有幾條，每次都跑，也直接說出是哪一種錯。
# 結束碼：0 = 全部相同、1 = 有不同、2 = 無法測試。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 1 && -x "$1" ]] || { echo "用法：tests/test_shrunk.sh <bitexact>" >&2; exit 2; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
shopt -s nullglob
ELFS=()
for s in "$ROOT"/test/asm/shrunk/*.S; do
    elf="$WORK/$(basename "$s" .S).elf"
    riscv64-unknown-elf-gcc -march=rv32im_zicsr_zifencei -mabi=ilp32 -nostdlib -nostartfiles \
        -I"$ROOT/test/asm" -T "$ROOT/test/asm/elf_sample.ld" "$s" -o "$elf" || { echo "無法測試：$s 組譯失敗" >&2; exit 2; }
    ELFS+=("$elf")
done
[[ ${#ELFS[@]} -gt 0 ]] || { echo "無法測試：test/asm/shrunk/ 裡沒有程式" >&2; exit 2; }
bash "$ROOT/scripts/diff_spike.sh" --bitexact "$1" --max-insns 10000 --spike-insns 100000 "${ELFS[@]}"
