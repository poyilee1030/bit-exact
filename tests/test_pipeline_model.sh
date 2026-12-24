#!/usr/bin/env bash
# tests/test_pipeline_model.sh — CPU 管線模型的端到端測試（Step 32）：
#   1. 每一支程式，C++ 逐週期的模型和 Python 的公式（scripts/golden/pipeline.py）週期數與每一種停頓都相同
#   2. 開與不開 --cpu-model=pipeline，逐指令紀錄與程式的輸出逐位元組相同
#   3. 命令列：--pipeline-view 的圖、用法錯誤
#
# 用法：tests/test_pipeline_model.sh <bitexact> <建置目錄> [隨機程式幾支，預設 100]
# 結束碼：0 = 全部通過、1 = 有失敗、2 = 無法測試。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -ge 2 && -x "$1" && -d "$2" ]] || { echo "用法：tests/test_pipeline_model.sh <bitexact> <建置目錄> [支數]" >&2; exit 2; }
BIN="$(realpath "$1")"; BUILD="$2"; COUNT="${3:-100}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
fail=0

# 六種設定：forwarding 開、關 × 三種分支預測。
CONFIGS="on:none on:bht on:btb off:none off:bht off:btb"
FW_CONFIGS="on:none on:btb off:none off:bht"  # C 程式的紀錄長，只挑四種；六種全部由隨機程式涵蓋
# 一支 ELF：先比沒開模型時的紀錄與輸出；再每一種設定比 C++ 與公式印的兩行。相同就印出來。
one() {
    local elf="$1" d="$WORK/$2" rc=0 c f p opt
    mkdir -p "$d"
    "$BIN" run "$elf" --max-insns 5000000 --cpu-model=pipeline --trace "$d/on.log" >"$d/on.out" 2>"$d/on.err" || rc=$?
    "$BIN" run "$elf" --max-insns 5000000 --trace "$d/off.log" >"$d/off.out" 2>/dev/null || true
    [[ $rc == 0 ]] || { echo "FAIL $2：程式沒有通過：$(tail -n 1 "$d/on.err")"; return 1; }
    cmp -s "$d/on.log" "$d/off.log" && cmp -s "$d/on.out" "$d/off.out" ||
        { echo "FAIL $2：開了模型之後，紀錄或輸出不同"; return 1; }
    for c in $CONFIGS; do
        f="${c%:*}"; p="${c#*:}"; opt=()
        [[ $f == on ]] || opt=(--no-forwarding)
        "$BIN" run "$elf" --max-insns 5000000 --cpu-model=pipeline --branch-predictor=$p "${opt[@]}" 2>&1 >/dev/null |
            grep -E '^(PIPELINE|PREDICT) ' >"$d/cxx" || { echo "FAIL $2：$c 沒有印出週期數"; return 1; }
        python3 "$ROOT/scripts/golden/pipeline.py" --forwarding $f --predictor $p --trace "$d/on.log" >"$d/py" 2>&1 || true
        cmp -s "$d/cxx" "$d/py" || { echo "FAIL $2：$c，C++ 和公式不同"; cat "$d/cxx" "$d/py"; return 1; }
        { echo "  $c"; sed 's/^/    /' "$d/cxx"; } >>"$d/all"
    done
    # 一次寫出去：好幾支同時跑，分開寫會混在一起。
    printf '%s\n' "same $2；mret $(grep -c '(0x30200073)' "$d/on.log" || true) 次
$(cat "$d/all")"
    rm -rf "$d"
}
random_one() {
    local s="$1"
    python3 "$ROOT/scripts/gen_random_rv32.py" --seed "$s" --length 300 -o "$WORK/r$s.S" &&
        riscv64-unknown-elf-gcc -march=rv32im_zicsr_zifencei -mabi=ilp32 -nostdlib -nostartfiles \
            -I"$ROOT/test/asm" -T "$ROOT/test/asm/elf_sample.ld" "$WORK/r$s.S" -o "$WORK/r$s.elf" ||
        { echo "FAIL random$s：產生或組譯失敗"; return 1; }
    one "$WORK/r$s.elf" "random$s"
}
export -f one random_one
export BIN ROOT WORK CONFIGS

# 三支 C 程式的 O2、O0，加上一支有中斷與 wfi 的組語。
names=(fw/{crc32,sort,matmul}-O{2,0} test/asm/npu_irq)
printf '%s\n' "${names[@]}" | CONFIGS="$FW_CONFIGS" xargs -P "$(nproc)" -I{} bash -c 'one "$1/$2.elf" "$(basename "$2")"' _ "$BUILD" {} >"$WORK/fw.txt" || fail=1
cat "$WORK/fw.txt"
seq 1 "$COUNT" | xargs -P "$(nproc)" -I{} bash -c 'random_one "$1"' _ {} >"$WORK/random.txt" || fail=1
grep -A4 '^FAIL' "$WORK/random.txt" || true
echo "隨機程式：$COUNT 支，$(grep -c '^same' "$WORK/random.txt" || true) 支相同"
# 排空也可能只是 CSR 指令；真的從 trap 回來過，才算測到「從紀錄裡找 trap」。
grep -q 'mret [1-9]' "$WORK/random.txt" || { echo "FAIL 隨機程式裡沒有任何 mret：沒有測到 trap"; fail=1; }

# 命令列
check() {  # check <說明> <預期結束碼> <要出現的字> <參數…>
    local what="$1" want="$2" text="$3" rc=0 out
    shift 3
    out="$("$BIN" "$@" 2>&1)" || rc=$?
    if [[ $rc == "$want" && "$out" == *"$text"* ]]; then echo "ok   $what"; else
        echo "FAIL $what：結束碼 $rc（預期 $want）"; echo "$out" | head -n 5; fail=1
    fi
}
elf="$BUILD/fw/crc32-O2.elf"
check "第 1 條從週期 1 開始" 0 $'  1    2    3    4    5' run "$elf" --cpu-model=pipeline --pipeline-view 1:3
check "第 1 條就是入口" 0 $'\n80000000  ' run "$elf" --cpu-model=pipeline --pipeline-view 1:1
check "開著模型時，--stats 說時間不能當模擬速度" 0 "不代表模擬速度" run "$elf" --cpu-model=pipeline --stats
check "超出範圍有說" 0 "沒有第 4000000 條" run "$elf" --cpu-model=pipeline --pipeline-view 4000000:4000001
check "只有 --pipeline-view" 2 "用法" run "$elf" --pipeline-view 1:3
check "只有 --no-forwarding" 2 "用法" run "$elf" --no-forwarding
check "不認得的預測器" 2 "用法" run "$elf" --cpu-model=pipeline --branch-predictor=tage
check "只有 --branch-predictor" 2 "用法" run "$elf" --branch-predictor=btb
check "範圍反過來" 2 "用法" run "$elf" --cpu-model=pipeline --pipeline-view 3:1
check "範圍太大" 2 "用法" run "$elf" --cpu-model=pipeline --pipeline-view 1:201
check "不認得的模型" 2 "用法" run "$elf" --cpu-model=ooo
exit "$fail"
