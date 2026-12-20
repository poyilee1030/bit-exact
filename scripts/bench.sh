#!/usr/bin/env bash
# scripts/bench.sh — 量模擬器的速度（Step 10）：固定的程式、固定的次數、取中位數。
#
# 用法：scripts/bench.sh --bitexact <路徑> --fw-dir <fw 建置目錄> [--runs N] [--no-decode-cache]
#
#   程式：fw/bench/bench.c 的 bench-O2.elf（約 4800 萬條指令）；--runs 預設 5。
#   每跑一次都把程式的輸出和 x86 版（host_bench）比：變快但算錯不算數。
#   速度只有在 Release 建置（-O2）下才有意義；Debug 開了 sanitizer，慢十倍以上。
#   --no-decode-cache 原樣交給 bitexact run：同一個執行檔量「沒有解碼快取」的基線。
#
# 結束碼：0 = 量完；1 = 有一次沒通過或輸出不對；2 = 用法錯誤、找不到檔案。
set -euo pipefail

usage() {
    echo "用法：scripts/bench.sh --bitexact <路徑> --fw-dir <fw 建置目錄> [--runs N] [--no-decode-cache]" >&2
    exit 2
}

# EXTRA 常常是空的：展開寫成 ${EXTRA[@]+"${EXTRA[@]}"}，bash 4.4 以前在 set -u 下展開空陣列會報錯。
BITEXACT=""; FW=""; RUNS=5; EXTRA=()
while [[ $# -gt 0 ]]; do
    case "$1" in
        --bitexact) [[ $# -ge 2 ]] || usage; BITEXACT="$2"; shift 2 ;;
        --fw-dir)   [[ $# -ge 2 ]] || usage; FW="$2"; shift 2 ;;
        --runs)     [[ $# -ge 2 && "$2" =~ ^[1-9][0-9]*$ ]] || usage; RUNS="$2"; shift 2 ;;
        --no-decode-cache) EXTRA=(--no-decode-cache); shift ;;
        *) usage ;;
    esac
done
[[ -n "$BITEXACT" && -n "$FW" ]] || usage
[[ -x "$BITEXACT" ]] || { echo "找不到 bitexact：$BITEXACT" >&2; exit 2; }
ELF="$FW/bench-O2.elf"; HOST="$FW/host_bench"
[[ -f "$ELF" && -x "$HOST" ]] || { echo "$FW 裡沒有 bench-O2.elf 或 host_bench（先建置）" >&2; exit 2; }

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
"$HOST" > "$WORK/expected"

mips=()
for ((i = 1; i <= RUNS; i++)); do
    rc=0; "$BITEXACT" run "$ELF" --max-insns 1000000000 --stats ${EXTRA[@]+"${EXTRA[@]}"} > "$WORK/out" 2> "$WORK/err" || rc=$?
    if [[ "$rc" != 0 ]]; then
        echo "第 $i 次沒有通過（結束碼 $rc）：$(grep -m1 . "$WORK/err" || echo 'stderr 是空的')"
        exit 1
    fi
    if ! cmp -s "$WORK/expected" "$WORK/out"; then
        echo "第 $i 次的輸出和 x86 版不同："
        diff -u --label x86 --label bitexact "$WORK/expected" "$WORK/out" | sed 's/^/    /' || true
        exit 1
    fi
    line="$(grep -m1 '^STATS' "$WORK/err" || true)"
    m="$(sed -nE 's/.*、([0-9]+\.[0-9]+) MIPS$/\1/p' <<<"$line")"
    s="$(sed -nE 's/.*、([0-9]+\.[0-9]+) 秒、.*/\1/p' <<<"$line")"
    [[ -n "$m" ]] || { echo "第 $i 次沒有印出 MIPS：${line:-沒有 STATS 那一行}"; exit 1; }
    echo "第 $i 次：$m MIPS（$s 秒）"
    mips+=("$m")
done

# 中位數：排序後取中間那一個（偶數次取中間兩個的平均）；差距 = (最快 − 最慢) ÷ 中位數。
printf '%s\n' "${mips[@]}" | sort -g | awk '
    { v[NR] = $1 }
    END {
        med = (NR % 2) ? v[(NR + 1) / 2] : (v[NR / 2] + v[NR / 2 + 1]) / 2
        printf "中位數 %.2f MIPS；最快與最慢差 %.1f %%（%d 次）\n", med, (v[NR] - v[1]) / med * 100, NR
    }'
