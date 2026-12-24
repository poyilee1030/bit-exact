#!/usr/bin/env bash
# tests/test_tlm_at.sh — Step 42：核心和 NPU 的 DMA 搶匯流排（docs/bus-spec.md），答案不變、時間算得出來。
#
# 用法：tests/test_tlm_at.sh <bitexact> <bitexact-tlm> <fw 建置目錄>
#   沒有人搶（只有核心，或核心停在 wfi 等 NPU）：和原本逐指令相同
#   有人搶：檢查碼與預測相同；NPU 的 CYCLES = 規格的公式 + DMA 等的週期
# 結束碼：0 = 全過、1 = 有不同、2 = 無法量測。
set -euo pipefail

[[ $# -eq 3 ]] || { echo "用法：tests/test_tlm_at.sh <bitexact> <bitexact-tlm> <fw 建置目錄>" >&2; exit 2; }
BX="$1"; TLM="$2"; FW="$3"
[[ -x "$BX" && -x "$TLM" ]] || { echo "無法量測：找不到 $BX 或 $TLM（先建置；bitexact-tlm 要 libsystemc-dev）" >&2; exit 2; }
for e in npu_demo_poll npu_demo_irq npu_rtos_bg npu_demo_bad two_tasks; do
    [[ -f "$FW/$e.elf" ]] || { echo "無法量測：找不到 $FW/$e.elf（先建置）" >&2; exit 2; }
done

MAX=30000000
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
PASSED=0; FAILED=0
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; FAILED=$((FAILED + 1)); }
at() { # 名字 ELF 其他參數…
    local n="$1" e="$2"; shift 2
    rc=0; "$TLM" run "$FW/$e.elf" --max-insns "$MAX" --bus=at --stats "$@" > "$WORK/$n.out" 2> "$WORK/$n.err" || rc=$?
}
answers() { grep -E '^(layer|pred|correct|background ok)' "$1" || true; }
npu_cycles() { sed -n 's/^stats npu_cycles //p' "$1"; }
field() { # 檔案 master 樣式：匯流排那幾行裡的一個數字
    grep "$2" "$1" | grep -oE "$3" | grep -oE '[0-9]+' | head -1 || true
}
total() { field "$1" '匯流排' '[0-9]+ 個週期'; }

# 1. 沒有人搶：和 bitexact run 一個字都不差（統計另外印在 stderr，不比）。
for e in npu_demo_irq npu_demo_bad two_tasks; do
    a=0; "$BX" run "$FW/$e.elf" --max-insns "$MAX" --trace >(sha256sum > "$WORK/a.sha") > "$WORK/a.out" 2> "$WORK/a.err" || a=$?
    at b "$e" --trace >(sha256sum > "$WORK/b.sha")
    for _ in $(seq 50); do [[ -s "$WORK/a.sha" && -s "$WORK/b.sha" ]] && break; sleep 0.1; done  # 等算雜湊的那兩個寫完
    grep -v '^STATS' "$WORK/b.err" > "$WORK/b.msg" || true
    if [[ "$a" == "$rc" && -s "$WORK/a.sha" ]] && cmp -s "$WORK/a.sha" "$WORK/b.sha" && cmp -s "$WORK/a.out" "$WORK/b.out" &&
       cmp -s "$WORK/a.err" "$WORK/b.msg" && [[ "$(field "$WORK/b.err" '核心' '等了 [0-9]+')" == 0 && "$(field "$WORK/b.err" 'DMA' '等了 [0-9]+')" == 0 ]]; then
        pass "$e：沒有人搶，和原本逐指令相同（核心 $(field "$WORK/b.err" '核心' '[0-9]+ 筆') 筆、DMA $(field "$WORK/b.err" 'DMA' '[0-9]+ 筆') 筆，都沒有等）"
    else
        fail "$e：應該沒有人搶：$(grep -E '核心|DMA' "$WORK/b.err")"
    fi
done

# 2. 有人搶。公式：寬 8 時就是原本的 CYCLES；寬 4、16 時多（少）的剛好是佔用的週期差，用中斷版（沒有人搶）量。
declare -A formula
for w in 4 8 16; do at "irq$w" npu_demo_irq --bus-width=$w; formula[$w]="$(npu_cycles "$WORK/irq$w.out")"; done
"$BX" run "$FW/npu_demo_irq.elf" --max-insns "$MAX" > "$WORK/ref.out" 2> /dev/null
if [[ "${formula[8]}" == "$(npu_cycles "$WORK/ref.out")" ]] &&
   (( formula[4] - formula[8] == $(field "$WORK/irq4.err" DMA '佔 [0-9]+') - $(field "$WORK/irq8.err" DMA '佔 [0-9]+') )) &&
   (( formula[8] - formula[16] == $(field "$WORK/irq8.err" DMA '佔 [0-9]+') - $(field "$WORK/irq16.err" DMA '佔 [0-9]+') )); then
    pass "寬 4、8、16：NPU 週期 ${formula[4]}、${formula[8]}、${formula[16]}，差別就是搬運的週期"
else
    fail "寬度：${formula[4]}、${formula[8]}、${formula[16]}"
fi

for e in npu_demo_poll npu_rtos_bg; do
    "$BX" run "$FW/$e.elf" --max-insns "$MAX" > "$WORK/ref.out" 2> /dev/null
    answers "$WORK/ref.out" > "$WORK/ref.ans"
    for p in fixed rr; do
        bad=""; line=""
        for w in 4 8 16; do
            at x "$e" --bus-policy=$p --bus-width=$w
            answers "$WORK/x.out" > "$WORK/x.ans"
            cw="$(field "$WORK/x.err" '核心' '等了 [0-9]+')"; dw="$(field "$WORK/x.err" DMA '等了 [0-9]+')"
            [[ "$rc" == 0 && -s "$WORK/ref.ans" ]] && cmp -s "$WORK/ref.ans" "$WORK/x.ans" || bad+=" 寬 $w 的答案不同（結束碼 $rc）"
            if [[ -z "$cw" || -z "$dw" ]]; then bad+=" 寬 $w：沒有印統計（結束碼 $rc：$(head -1 "$WORK/x.err")）"; continue; fi
            (( cw > 0 && dw > 0 )) || bad+=" 寬 $w：應該有人等（核心 $cw、DMA $dw）"
            (( $(npu_cycles "$WORK/x.out") == formula[$w] + dw )) || bad+=" 寬 $w：CYCLES $(npu_cycles "$WORK/x.out") ≠ ${formula[$w]} + $dw"
            if [[ "$p" == rr ]] && (( $(field "$WORK/x.err" DMA '最久一次 [0-9]+') > 1 )); then bad+=" 寬 $w：輪流時 DMA 等了超過 1 個週期"; fi
            line+="；寬 $w：核心等 $cw、DMA 等 $dw"
        done
        if [[ -z "$bad" ]]; then pass "$e（$p）：答案相同，CYCLES = 公式 + 等待$line"; else fail "$e（$p）：$bad"; fi
    done
done

# 輪詢版做的事固定，所以總時間不會比沒有人搶時短。
at x npu_demo_poll
lt="$("$BX" run "$FW/npu_demo_poll.elf" --max-insns "$MAX" 2>&1 >/dev/null | grep -oE '[0-9]+ 步' | head -1 | tr -dc 0-9)"
if (( $(total "$WORK/x.err") >= lt )); then pass "輪詢版的總時間 $(total "$WORK/x.err") ≥ 沒有人搶的 $lt"; else fail "總時間 $(total "$WORK/x.err") < $lt"; fi

bad=""
for args in "--bus=at --quantum 10" "--bus=at --npu-model=rtl" "--bus=at --npu-model=functional" "--bus-width=4" "--bus=at --bus-width=5" "--bus=at --bus-policy=x"; do
    # shellcheck disable=SC2086
    rc=0; "$TLM" run "$FW/npu_demo_bad.elf" $args > /dev/null 2>&1 || rc=$?
    [[ "$rc" == 2 ]] || bad+=" $args（$rc）"
done
if [[ -z "$bad" ]]; then pass "不能配在一起的選項：用法錯誤"; else fail "應該是用法錯誤：$bad"; fi

echo "$PASSED 個通過、$FAILED 個失敗"
[[ "$FAILED" == 0 ]]
