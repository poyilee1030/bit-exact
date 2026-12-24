#!/usr/bin/env bash
# scripts/diff_spike.sh — 同一個 ELF 給本模型和 Spike 各跑一次，逐指令比對紀錄，指出第一個分歧點。
#
# 用法：scripts/diff_spike.sh --bitexact <路徑> [--max-insns N] [--spike-insns N] [--keep <目錄>] [--from-list <檔案>] <elf>...
#   --bitexact   要比的 bitexact 執行檔
#   --max-insns  兩邊的步數上限，預設 100000
#   --spike-insns Spike 的步數上限另外給（預設和 --max-insns 相同）。Spike 每 5000 步算一批，發生例外時
#                這一批提早結束，上限仍然扣掉 5000：例外多的程式跑不到結尾就被停下（Step 27）
#   --keep       把兩邊的紀錄留在這個目錄（<elf 名字>.ours.log／.spike.log），方便自己看
#   --from-list  從檔案讀 ELF 的路徑（一行一個），例如 scripts/run_riscv_tests.sh 寫的 tests.list
#
# Spike 的設定（D17）：--isa=rv32im_zicsr_zicntr --priv=m --triggers=0，和本模型實作的範圍一致：
#   RV32IM（M 擴充在 Step 8 加入）；只有 M-mode；有 cycle／instret；沒有 debug trigger（tdata1、tdata2 是常數 0，沒有 tcontrol）。
#
# 結束碼：0 = 每個都相同、1 = 有分歧、2 = 無法比對（工具不在、用法錯誤、紀錄讀不到）。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ISA="rv32im_zicsr_zicntr"
BITEXACT=""
MAX=100000
SPIKE_MAX=""
KEEP=""
ELFS=()

die2() { echo "無法比對：$*" >&2; exit 2; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --bitexact) [[ $# -ge 2 ]] || die2 "--bitexact 後面要接路徑"; BITEXACT="$2"; shift 2 ;;
        --max-insns) [[ $# -ge 2 ]] || die2 "--max-insns 後面要接數字"; MAX="$2"; shift 2 ;;
        --spike-insns) [[ $# -ge 2 ]] || die2 "--spike-insns 後面要接數字"; SPIKE_MAX="$2"; shift 2 ;;
        --keep) [[ $# -ge 2 ]] || die2 "--keep 後面要接目錄"; KEEP="$2"; shift 2 ;;
        --from-list)
            [[ $# -ge 2 ]] || die2 "--from-list 後面要接檔案"
            [[ -f "$2" ]] || die2 "找不到清單 $2（先跑 scripts/run_riscv_tests.sh）"
            while IFS= read -r line; do [[ -n "$line" ]] && ELFS+=("$line"); done < "$2"
            shift 2 ;;
        -*) die2 "不認得的參數：$1（用法見腳本開頭）" ;;
        *) ELFS+=("$1"); shift ;;
    esac
done
[[ -n "$BITEXACT" ]] || die2 "要用 --bitexact 指定執行檔"
[[ -x "$BITEXACT" ]] || die2 "找不到可執行的 $BITEXACT（先建置）"
[[ ${#ELFS[@]} -gt 0 ]] || die2 "沒有給 ELF 檔"
[[ "$MAX" =~ ^[1-9][0-9]*$ ]] || die2 "--max-insns 要是正整數"
SPIKE_MAX="${SPIKE_MAX:-$MAX}"
[[ "$SPIKE_MAX" =~ ^[1-9][0-9]*$ ]] || die2 "--spike-insns 要是正整數"
for t in spike riscv64-unknown-elf-readelf riscv64-unknown-elf-nm python3; do
    command -v "$t" >/dev/null 2>&1 || die2 "找不到 $t（照 docs/setup.md 安裝）"
done

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
[[ -z "$KEEP" ]] || mkdir -p "$KEEP"

same=0; diff=0
declare -A SEEN=()
for elf in "${ELFS[@]}"; do
    name="$(basename "$elf")"
    # 同名的 ELF（不同目錄）：紀錄檔加上第幾個，免得互相蓋掉。
    if [[ -n "${SEEN[$name]:-}" ]]; then
        SEEN[$name]=$((SEEN[$name] + 1)); name="$name.${SEEN[$name]}"
    else
        SEEN[$name]=1
    fi
    [[ -f "$elf" ]] || die2 "找不到 $elf"
    # 不是 ELF 時 readelf／nm 會失敗；在 pipefail 下要接住，改成下一行的「讀不到」。
    entry="$(riscv64-unknown-elf-readelf -h "$elf" 2>/dev/null | awk '/Entry point address/ {print $4}')" || true
    tohost="$(riscv64-unknown-elf-nm "$elf" 2>/dev/null | awk '$3 == "tohost" {print "0x" $1}')" || true
    [[ -n "$entry" && -n "$tohost" ]] || die2 "$name：讀不到入口或 tohost 符號"

    ours="$WORK/$name.ours.log"; ref="$WORK/$name.spike.log"
    # 兩邊各自的結果（通過、失敗）不重要，重要的是兩邊做的事一樣；所以忽略它們的結束碼，
    # 只有「跑不起來」（載入失敗、用法錯誤）才停下來。
    rc=0; "$BITEXACT" run "$elf" --max-insns "$MAX" --trace "$ours" >/dev/null 2>"$WORK/err" || rc=$?
    [[ "$rc" != 2 ]] || die2 "$name：bitexact 沒辦法執行（$(head -1 "$WORK/err")）"
    # stdin 接 /dev/null：Spike 的 UART 會讀終端機的鍵盤，讀到字元時 LSR 的讀值就和本模型不同。
    rc=0; timeout 120 spike --isa="$ISA" --priv=m --triggers=0 --log-commits --instructions="$SPIKE_MAX" "$elf" \
        </dev/null >/dev/null 2>"$ref" || rc=$?
    [[ "$rc" != 124 ]] || die2 "$name：Spike 超過 120 秒沒有結束"
    [[ -z "$KEEP" ]] || cp "$ours" "$ref" "$KEEP/"

    rc=0
    out="$(python3 "$ROOT/scripts/diff_trace.py" --ours "$ours" --ref "$ref" \
        --entry "$entry" --tohost "$tohost" 2>&1)" || rc=$?
    case "$rc" in
        0) printf 'SAME     %s：%s\n' "$name" "${out#相同：}"; same=$((same + 1)) ;;
        1) printf 'DIFF     %s\n%s\n' "$name" "$(sed 's/^/    /' <<<"$out")"; diff=$((diff + 1)) ;;
        *) die2 "$name：$out" ;;
    esac
done

echo
echo "相同 $same、不同 $diff（共 $((same + diff))）"
[[ "$diff" -eq 0 ]]
