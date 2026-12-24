#!/usr/bin/env bash
# scripts/run_random.sh — 產生一批隨機指令程式，和 Spike 逐指令比對；有不同就留下種子與程式（Step 27）。
#
# 用法：scripts/run_random.sh --bitexact <路徑> [--count C] [--seed S] [--length N] [--weight 名字=數字]…
#                             [--keep <目錄>] [--logs <目錄>] [--jobs J]
#   --count   幾支程式，預設 200；種子是 S、S+1、…、S+C-1
#   --seed    第一個種子，預設 1
#   --length  每支程式幾項（scripts/gen_random_rv32.py），預設 300
#   --keep    有不同時，把程式、ELF、兩邊的紀錄留在這個目錄；預設 build/random-fail
#   --logs    把每一支（和 Spike 相同的也留）本模型的紀錄放進這個目錄（seed<N>.log），給 scripts/isa_coverage.py 用
#
# 有不同時自動把第一支縮成最短（scripts/shrink.py），放在同一個目錄的 seed<N>.small.S。
# 結束碼：0 = 每支都相同、1 = 有分歧（印出種子、第一個不同、重現的命令）、2 = 無法比對。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BITEXACT=""; COUNT=200; SEED=1; LENGTH=300; KEEP="$ROOT/build/random-fail"; JOBS="$(nproc)"; LOGS=""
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
        --logs) LOGS="$2" ;;
        --jobs) JOBS="$2" ;;
        *) die2 "不認得的參數：$1（用法見腳本開頭）" ;;
    esac
    shift 2
done
[[ -n "$BITEXACT" && -x "$BITEXACT" ]] || die2 "要用 --bitexact 指定建好的執行檔"
for v in "$COUNT" "$LENGTH" "$JOBS"; do
    [[ "$v" =~ ^[1-9][0-9]*$ ]] || die2 "--count、--length、--jobs 要是正整數：$v"
done
[[ "$SEED" =~ ^(0|[1-9][0-9]{0,17})$ ]] || die2 "--seed 要是 0 以上、18 位數以內的整數：$SEED"
[[ ${#COUNT} -le 9 && ${#LENGTH} -le 9 ]] || die2 "--count、--length 太大：$COUNT、$LENGTH"
command -v riscv64-unknown-elf-gcc >/dev/null 2>&1 || die2 "找不到 riscv64-unknown-elf-gcc（照 docs/setup.md 安裝）"

if [[ -n "$LOGS" ]]; then rm -f "$LOGS"/seed*.log; mkdir -p "$LOGS"; fi  # 上一批的不能混進來

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# 步數上限。程式一定會結束，上限只是保險：一項最多在 6 圈的迴圈裡，每圈最多幾條，再加上例外的處理程式（約 10 條），
# 算 100 條綽綽有餘。Spike 每個例外少算 5000 步（diff_spike.sh 的 --spike-insns），一項最多 6 個例外。
MAX=$((LENGTH * 100 + 10000))
SPIKE_MAX=$((LENGTH * 30000 + MAX))

# 一支程式：產生 → 組譯 → 比對。結果寫進 <種子>.out，結束碼寫進 <種子>.rc。
one() {
    local seed="$1" d="$WORK" rc=0
    shift
    python3 "$ROOT/scripts/gen_random_rv32.py" --seed "$seed" --length "$LENGTH" "$@" -o "$d/seed$seed.S" 2>"$d/$seed.out" &&
        riscv64-unknown-elf-gcc -march=rv32im_zicsr_zifencei -mabi=ilp32 -nostdlib -nostartfiles \
            -I"$ROOT/test/asm" -T "$ROOT/test/asm/elf_sample.ld" "$d/seed$seed.S" -o "$d/seed$seed.elf" 2>"$d/$seed.out" ||
        { echo 2 > "$d/$seed.rc"; return 0; }
    bash "$ROOT/scripts/diff_spike.sh" --bitexact "$BITEXACT" --max-insns "$MAX" --spike-insns "$SPIKE_MAX" \
        --keep "$d/log$seed" "$d/seed$seed.elf" >"$d/$seed.out" 2>&1 || rc=$?
    # 兩邊都跑到上限，diff_spike.sh 說「到那裡為止相同」；但這裡的程式一定要結束，沒有結束就是產生器或外框壞了。
    if [[ "$rc" == 0 ]] && ! grep -qE '^SAME.*：[0-9]+ 條逐指令一致' "$d/$seed.out"; then
        echo "程式沒有結束（跑了 $MAX 步還沒寫 tohost）" > "$d/$seed.out"
        rc=2
    fi
    echo "$rc" > "$d/$seed.rc"
    [[ -z "$LOGS" || "$rc" == 2 ]] || cp "$d/log$seed/seed$seed.elf.ours.log" "$LOGS/seed$seed.log"
    [[ "$rc" != 0 ]] || rm -rf "$d/log$seed" "$d/seed$seed.elf"
}
export -f one
export WORK ROOT LENGTH BITEXACT MAX SPIKE_MAX LOGS

seq "$SEED" $((SEED + COUNT - 1)) | xargs -P "$JOBS" -I{} bash -c 'one "$@"' _ {} "${WEIGHTS[@]}"

same=0; insns=0; bad=(); broken=()
for ((s = SEED; s < SEED + COUNT; ++s)); do
    rc="$(cat "$WORK/$s.rc" 2>/dev/null || echo 2)"
    case "$rc" in
        0) same=$((same + 1)); insns=$((insns + $(sed -nE 's/^SAME.*：([0-9]+) 條.*/\1/p' "$WORK/$s.out"))) ;;
        1) bad+=("$s") ;;
        *) broken+=("$s") ;;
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
    # 自動縮成最短的（Step 30）。縮不成不影響上面的結果；100 秒到了就拿目前最短的。
    if small="$(timeout 180 python3 "$ROOT/scripts/shrink.py" "$KEEP/seed$first.S" --bitexact "$BITEXACT" --seconds 100 2>&1)"; then
        echo "縮短：$small"
        sed -n '/RANDOM_ZERO/,/RANDOM_END/p' "$KEEP/seed$first.small.S" | sed '1d;$d'
    else
        echo "沒有縮短：$(tail -n 1 <<<"$small")"
    fi
fi
echo "相同 $same、不同 ${#bad[@]}（共 $COUNT 支），相同的程式合計 $insns 條指令"
# 比不了的最後才說：不能讓它蓋掉真的分歧。
[[ ${#broken[@]} -eq 0 ]] || die2 "${#broken[@]} 支比不了，第一支是種子 ${broken[0]}：$(head -3 "$WORK/${broken[0]}.out" 2>/dev/null)"
[[ ${#bad[@]} -eq 0 ]]
