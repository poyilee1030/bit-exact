#!/usr/bin/env bash
# scripts/run_fw_apps.sh — 韌體的 C 程式：模擬器的輸出要和 x86 版一樣（預設也和 Spike 一樣）。
#
# 用法：scripts/run_fw_apps.sh --bitexact <路徑> --fw-dir <目錄> [--no-spike] [--max-insns N]
#   --fw-dir     韌體的建置目錄：每支程式 X 有 X-O0.elf、X-O2.elf（RV32IM 版）與 host_X（x86 版）
#   --no-spike   不跑 Spike（預設要跑：三方的輸出都要相同）
#   --max-insns  模擬器的步數上限，預設 10000000
#
# 每支程式、每個最佳化等級都要：x86 版結束碼 0、模擬器通過（main 回傳 0）、輸出逐位元組相同。
# 結束碼：0 = 全部相同且通過、1 = 有不同或失敗、2 = 無法量測（用法錯誤、工具或檔案不在）。
set -euo pipefail

BITEXACT=""
FW=""
SPIKE=1
MAX=10000000
ISA="rv32im_zicsr_zicntr"  # 和 scripts/diff_spike.sh 一樣（D17）

die2() { echo "無法量測：$*" >&2; exit 2; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --bitexact) [[ $# -ge 2 ]] || die2 "--bitexact 後面要接路徑"; BITEXACT="$2"; shift 2 ;;
        --fw-dir) [[ $# -ge 2 ]] || die2 "--fw-dir 後面要接目錄"; FW="$2"; shift 2 ;;
        --no-spike) SPIKE=0; shift ;;
        --max-insns) [[ $# -ge 2 ]] || die2 "--max-insns 後面要接數字"; MAX="$2"; shift 2 ;;
        *) die2 "不認得的參數：$1（用法見腳本開頭）" ;;
    esac
done
[[ -n "$BITEXACT" ]] || die2 "要用 --bitexact 指定執行檔"
[[ -x "$BITEXACT" ]] || die2 "找不到可執行的 $BITEXACT（先建置）"
[[ -n "$FW" ]] || die2 "要用 --fw-dir 指定韌體的建置目錄"
[[ -d "$FW" ]] || die2 "找不到目錄 $FW"
[[ "$MAX" =~ ^[1-9][0-9]*$ ]] || die2 "--max-insns 要是正整數"
if [[ "$SPIKE" == 1 ]]; then command -v spike >/dev/null 2>&1 || die2 "找不到 spike（或加 --no-spike）"; fi

# 程式清單從 X-O0.elf 來（不從 host_* 來：量速度用的 bench 只有 -O2，不在三方比對裡）。
apps=()
for e in "$FW"/*-O0.elf; do
    [[ -f "$e" ]] || continue
    app="${e##*/}"; app="${app%-O0.elf}"
    [[ -x "$FW/host_$app" ]] || die2 "有 $app-O0.elf 卻沒有 host_$app（先建置）"
    apps+=("$app")
done
[[ ${#apps[@]} -gt 0 ]] || die2 "$FW 裡沒有任何 *-O0.elf 程式（先建置）"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

same=0; bad=0
for app in "${apps[@]}"; do
    rc=0; "$FW/host_$app" > "$WORK/host.out" 2>"$WORK/host.err" || rc=$?
    if [[ "$rc" != 0 ]]; then
        printf 'FAIL     %s：x86 版回傳 %s\n' "$app" "$rc"; bad=$((bad + 1)); continue
    fi
    for opt in O0 O2; do
        elf="$FW/$app-$opt.elf"
        [[ -f "$elf" ]] || die2 "找不到 $elf"
        rc=0; "$BITEXACT" run "$elf" --max-insns "$MAX" > "$WORK/model.out" 2>"$WORK/model.err" || rc=$?
        [[ "$rc" != 2 ]] || die2 "$app -$opt：bitexact 沒辦法執行（$(head -1 "$WORK/model.err")）"
        # 當掉（sanitizer 中止、segfault）時沒有狀態行：grep 找不到不能讓 set -e 結束整支腳本。
        status="$(grep -E '^(PASS|FAIL|TIMEOUT)' "$WORK/model.err" | head -1 || true)"
        if [[ "$rc" != 0 && -z "$status" ]]; then
            printf 'FAIL     %s -%s：bitexact 結束碼 %s，沒有印出結果（%s）\n' "$app" "$opt" "$rc" \
                "$(grep -m1 . "$WORK/model.err" || echo 'stderr 是空的')"
            bad=$((bad + 1)); continue
        fi
        if [[ "$rc" != 0 ]]; then
            # crt0 把 main 的回傳值 n 寫成 (n << 1) | 1，bitexact 報成「第 n 項」。
            n="$(sed -nE 's/.*第 ([0-9]+) 項.*/\1/p' <<<"$status")"
            printf 'FAIL     %s -%s：%s\n' "$app" "$opt" "${n:+main 回傳 $n（}${status}${n:+）}"
            bad=$((bad + 1)); continue
        fi
        steps="$(sed -nE 's/.*（([0-9]+) 步）.*/\1/p' <<<"$status")"
        if ! diff -u --label "x86" --label "bitexact" "$WORK/host.out" "$WORK/model.out" > "$WORK/diff"; then
            printf 'DIFF     %s -%s：模擬器的輸出和 x86 不同\n' "$app" "$opt"
            sed 's/^/    /' "$WORK/diff"; bad=$((bad + 1)); continue
        fi
        if [[ "$SPIKE" == 1 ]]; then
            # Spike 的 UART 也在 0x10000000：它印的字就是 stdout。stdin 接 /dev/null：Spike 的 UART 會讀
            # 終端機的鍵盤，讀到字元時 LSR 多了 DR 位元，和本模型的 0x60 不同。
            rc=0; timeout 300 spike --isa="$ISA" --priv=m --triggers=0 "$elf" < /dev/null > "$WORK/spike.out" 2>/dev/null || rc=$?
            [[ "$rc" != 124 ]] || die2 "$app -$opt：Spike 超過 300 秒沒有結束"
            if [[ "$rc" != 0 ]]; then
                printf 'FAIL     %s -%s：Spike 的結束碼是 %s\n' "$app" "$opt" "$rc"; bad=$((bad + 1)); continue
            fi
            if ! diff -u --label "x86" --label "spike" "$WORK/host.out" "$WORK/spike.out" > "$WORK/diff"; then
                printf 'DIFF     %s -%s：Spike 的輸出和 x86 不同\n' "$app" "$opt"
                sed 's/^/    /' "$WORK/diff"; bad=$((bad + 1)); continue
            fi
        fi
        lines="$(wc -l < "$WORK/host.out")"
        printf 'SAME     %s -%s：%s 行輸出相同（%s 步）\n' "$app" "$opt" "$lines" "${steps:-?}"
        same=$((same + 1))
    done
done

echo
echo "相同 $same、不同 $bad（共 $((same + bad))）"
[[ "$bad" -eq 0 ]]
