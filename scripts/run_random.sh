#!/usr/bin/env bash
# scripts/run_random.sh — 產生一批隨機指令程式，和 Spike 逐指令比對；有不同就留下種子與程式（Step 27）。
#
# 用法：scripts/run_random.sh --bitexact <路徑> [--count C] [--seed S] [--length N] [--weight 名字=數字]…
#                             [--keep <目錄>] [--jobs J]
#   --count   幾支程式，預設 200；種子是 S、S+1、…、S+C-1
#   --seed    第一個種子，預設 1
#   --length  每支程式幾項（scripts/gen_random_rv32.py），預設 300
#   --keep    有不同時，把程式、ELF、兩邊的紀錄留在這個目錄；預設 build/random-fail
#
# 結束碼：0 = 每支都相同、1 = 有分歧（印出種子、第一個不同、重現的命令）、2 = 無法比對。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BITEXACT=""; COUNT=200; SEED=1; LENGTH=300; KEEP="$ROOT/build/random-fail"; JOBS="$(nproc)"
WEIGHTS=()

die2() { echo "無法比對：$*" >&2; exit 2; }

while [[ $# -gt 0 ]]; do
    [[ $# -ge 2 ]] || die2 "$1 後面要接一個值（用法見腳本開頭）"
    case "$1" in
        --bitexact) BITEXACT="$2" ;;
        --count) COUNT="$2" ;;
        --seed) SEED="$2" ;;
        --length) LENGTH="$2" ;;
        --weight) WEIGHTS+=(--weight "$2") ;;
        --keep) KEEP="$2" ;;
        --jobs) JOBS="$2" ;;
        *) die2 "不認得的參數：$1（用法見腳本開頭）" ;;
    esac
    shift 2
done
[[ -n "$BITEXACT" && -x "$BITEXACT" ]] || die2 "要用 --bitexact 指定建好的執行檔"
for v in "$COUNT" "$LENGTH" "$JOBS"; do
    [[ "$v" =~ ^[1-9][0-9]*$ ]] || die2 "--count、--length、--jobs 要是正整數：$v"
done
[[ "$SEED" =~ ^(0|[1-9][0-9]*)$ ]] || die2 "--seed 要是 0 以上的整數：$SEED"
command -v riscv64-unknown-elf-gcc >/dev/null 2>&1 || die2 "找不到 riscv64-unknown-elf-gcc（照 docs/setup.md 安裝）"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# 一支程式：產生 → 組譯 → 比對。結果寫進 <種子>.out，結束碼寫進 <種子>.rc。
one() {
    local seed="$1" d="$WORK" rc=0
    shift
    python3 "$ROOT/scripts/gen_random_rv32.py" --seed "$seed" --length "$LENGTH" "$@" -o "$d/seed$seed.S" 2>"$d/$seed.out" &&
        riscv64-unknown-elf-gcc -march=rv32im_zicsr_zifencei -mabi=ilp32 -nostdlib -nostartfiles \
            -I"$ROOT/test/asm" -T "$ROOT/test/asm/elf_sample.ld" "$d/seed$seed.S" -o "$d/seed$seed.elf" 2>"$d/$seed.out" ||
        { echo 2 > "$d/$seed.rc"; return 0; }
    # 步數上限：程式一定會結束，100000 綽綽有餘；Spike 的另外放寬，因為每個例外都讓它少算 5000 步。
    bash "$ROOT/scripts/diff_spike.sh" --bitexact "$BITEXACT" --max-insns 100000 --spike-insns 5000000 \
        --keep "$d/log$seed" "$d/seed$seed.elf" >"$d/$seed.out" 2>&1 || rc=$?
    echo "$rc" > "$d/$seed.rc"
    [[ "$rc" != 0 ]] || rm -rf "$d/log$seed" "$d/seed$seed.elf"
}
export -f one
export WORK ROOT LENGTH BITEXACT

seq "$SEED" $((SEED + COUNT - 1)) | xargs -P "$JOBS" -I{} bash -c 'one "$@"' _ {} "${WEIGHTS[@]}"

same=0; insns=0; bad=()
for ((s = SEED; s < SEED + COUNT; ++s)); do
    rc="$(cat "$WORK/$s.rc" 2>/dev/null || echo 2)"
    case "$rc" in
        0) same=$((same + 1)); insns=$((insns + $(sed -nE 's/^SAME.*：([0-9]+) 條.*/\1/p' "$WORK/$s.out"))) ;;
        1) bad+=("$s") ;;
        *) die2 "種子 $s：$(head -3 "$WORK/$s.out")" ;;
    esac
done

if [[ ${#bad[@]} -gt 0 ]]; then
    mkdir -p "$KEEP"
    for s in "${bad[@]}"; do cp -r "$WORK/seed$s.S" "$WORK/seed$s.elf" "$WORK/log$s/." "$KEEP/"; done
    first="${bad[0]}"
    echo "DIFF     種子 $first（第 $((first - SEED + 1)) 支程式）"
    sed -n '2,/^$/p' "$WORK/$first.out"
    echo "程式留在 $KEEP/seed$first.S，兩邊的紀錄是同目錄的 seed$first.elf.{ours,spike}.log"
    echo "重現：scripts/run_random.sh --bitexact $BITEXACT --seed $first --count 1 --length $LENGTH ${WEIGHTS[*]}"
    echo "不同的種子：${bad[*]}"
fi
echo "相同 $same、不同 ${#bad[@]}（共 $COUNT 支），相同的程式合計 $insns 條指令"
[[ ${#bad[@]} -eq 0 ]]
