#!/usr/bin/env bash
# tests/test_tlm_fw.sh — Step 41：有 NPU、計時器、中斷的韌體在 TLM 平台上跑。
#
# 用法：tests/test_tlm_fw.sh <bitexact> <bitexact-tlm> <fw 建置目錄> [--no-rtl]
#   每一步都對時（--quantum 1）：輸出、結束碼、訊息裡的步數、逐指令紀錄，全部和 bitexact run 相同
#   一次先跑 10、100、1000 步才對時：答案相同；步數與中斷的時機可以不同，印出來看
# 結束碼：0 = 全過、1 = 有不同、2 = 無法量測。
set -euo pipefail

[[ $# -ge 3 ]] || { echo "用法：tests/test_tlm_fw.sh <bitexact> <bitexact-tlm> <fw 建置目錄> [--no-rtl]" >&2; exit 2; }
BX="$1"; TLM="$2"; FW="$3"; RTL=1
[[ "${4:-}" == "--no-rtl" ]] && RTL=0
[[ -x "$BX" && -x "$TLM" ]] || { echo "無法量測：找不到 $BX 或 $TLM（先建置；bitexact-tlm 要 libsystemc-dev）" >&2; exit 2; }
ELFS="npu_demo_poll npu_demo_irq npu_demo_bad two_tasks rtos_queue_ok rtos_queue_stack rtos_queue_assert rtos_queue_trap npu_rtos_bg npu_rtos_noirq"
for e in $ELFS; do [[ -f "$FW/$e.elf" ]] || { echo "無法量測：找不到 $FW/$e.elf（先建置）" >&2; exit 2; }; done

MAX=30000000
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
PASSED=0; FAILED=0
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; FAILED=$((FAILED + 1)); }

# 逐指令紀錄有幾百 MB：邊寫邊算雜湊，不落地。
run_one() { # 名字 執行檔 參數…：.out、.err、.rc、.sha
    local n="$1" bin="$2" rc=0; shift 2
    mkfifo "$WORK/$n.fifo"
    sha256sum < "$WORK/$n.fifo" > "$WORK/$n.sha" & local hash=$!
    local hold; exec {hold}<> "$WORK/$n.fifo"  # 執行檔沒開紀錄檔就結束的話，還是有人關掉它，上面那個才等得到結尾
    "$bin" run "$@" --max-insns "$MAX" --trace "$WORK/$n.fifo" > "$WORK/$n.out" 2> "$WORK/$n.err" || rc=$?
    exec {hold}>&-; wait "$hash"; rm "$WORK/$n.fifo"
    echo "$rc" > "$WORK/$n.rc"
}
same() { # a 和 b 的四樣都相同？
    local x
    for x in rc out err sha; do
        cmp -s "$WORK/a.$x" "$WORK/b.$x" && continue
        echo "    $x 不同"; { diff "$WORK/a.$x" "$WORK/b.$x" || true; } | head -4 | sed 's/^/      /'
        return 1
    done
}
steps_of() { grep -oE '[0-9]+ 步' "$1" | head -1 | tr -dc '0-9'; }

for e in $ELFS; do
    run_one a "$BX" "$FW/$e.elf" & run_one b "$TLM" "$FW/$e.elf"; wait
    if same; then pass "$e：每一步對時，和原本完全相同（結束碼 $(cat "$WORK/b.rc")，$(steps_of "$WORK/b.err") 步）"; else fail "$e：和原本不同"; fi
done
if [[ "$RTL" == 1 ]]; then
    run_one a "$BX" "$FW/npu_rtos_bg.elf" --npu-model=rtl & run_one b "$TLM" "$FW/npu_rtos_bg.elf" --npu-model=rtl; wait
    if same; then pass "npu_rtos_bg，NPU 用 RTL：也完全相同"; else fail "NPU 用 RTL：和原本不同"; fi
fi

# 答案：和時間有關的行（stats、輪到誰幾次）不算。
answers() { grep -E '^(layer|pred|correct|received|queue|background ok|registers|safe)' "$1" || true; }
for e in npu_demo_irq npu_rtos_bg rtos_queue_ok two_tasks; do
    rc=0; "$BX" run "$FW/$e.elf" --max-insns "$MAX" > "$WORK/ref.out" 2> "$WORK/ref.err" || rc=$?
    answers "$WORK/ref.out" > "$WORK/ref.ans"
    line="$(steps_of "$WORK/ref.err")"; ok=1
    [[ "$rc" == 0 && -s "$WORK/ref.ans" ]] || ok=0
    for q in 10 100 1000; do
        rc=0; "$TLM" run "$FW/$e.elf" --max-insns "$MAX" --quantum "$q" > "$WORK/q.out" 2> "$WORK/q.err" || rc=$?
        answers "$WORK/q.out" > "$WORK/q.ans"
        if [[ "$rc" != 0 ]] || ! cmp -s "$WORK/ref.ans" "$WORK/q.ans"; then
            ok=0; echo "    一次 $q 步（結束碼 $rc）：$(cat "$WORK/q.err")"; { diff "$WORK/ref.ans" "$WORK/q.ans" || true; } | head -4
        fi
        line="$line、$(steps_of "$WORK/q.err")"
    done
    if [[ "$ok" == 1 ]]; then pass "$e：一次 1、10、100、1000 步，答案都相同；總步數 $line"; else fail "$e：答案隨對時的間隔改變"; fi
done

rc=0; "$TLM" run "$FW/npu_demo_bad.elf" --quantum 0 > /dev/null 2>&1 || rc=$?
if [[ "$rc" == 2 ]]; then pass "--quantum 0：用法錯誤"; else fail "--quantum 0：結束碼 $rc"; fi

echo "$PASSED 個通過、$FAILED 個失敗"
[[ "$FAILED" == 0 ]]
