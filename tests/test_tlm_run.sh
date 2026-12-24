#!/usr/bin/env bash
# tests/test_tlm_run.sh — Step 40：TLM 平台和原本的模擬器跑同一批 ELF，每一個字都要一樣。
#
# 用法：tests/test_tlm_run.sh <bitexact> <bitexact-tlm> <fw 建置目錄> [官方測試的清單]
#   清單：scripts/run_riscv_tests.sh 寫的 tests.list（沒給就用 build/riscv-tests/tests.list）
# 比四樣：stdout、stderr、結束碼、逐指令紀錄。
# 結束碼：0 = 全部相同、1 = 有不同、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -ge 3 ]] || { echo "用法：tests/test_tlm_run.sh <bitexact> <bitexact-tlm> <fw 建置目錄> [清單]" >&2; exit 2; }
BX="$1"; TLM="$2"; FW="$3"; LIST="${4:-$ROOT/build/riscv-tests/tests.list}"
[[ -x "$BX" && -x "$TLM" ]] || { echo "無法量測：找不到 $BX 或 $TLM（先建置；bitexact-tlm 要 libsystemc-dev）" >&2; exit 2; }
[[ -s "$LIST" ]] || { echo "無法量測：找不到 $LIST（先跑 scripts/run_riscv_tests.sh）" >&2; exit 2; }

WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
PASSED=0; FAILED=0; LINES_SAME=0
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; FAILED=$((FAILED + 1)); }

run_one() { # 名字 執行檔 參數…：.out、.err、.rc、.trace
    local n="$1" bin="$2" rc=0; shift 2
    "$bin" run "$@" --trace "$WORK/$n.trace" > "$WORK/$n.out" 2> "$WORK/$n.err" || rc=$?
    echo "$rc" > "$WORK/$n.rc"
}
compare() { # ELF [其他參數…]
    run_one a "$BX" "$@"; run_one b "$TLM" "$@"
    local x
    for x in rc out err trace; do
        if ! cmp -s "$WORK/a.$x" "$WORK/b.$x"; then
            echo "    $(basename "$1")：$x 不同"; { diff "$WORK/a.$x" "$WORK/b.$x" || true; } | head -4 | sed 's/^/      /'
            return 1
        fi
    done
    LINES_SAME=$((LINES_SAME + $(wc -l < "$WORK/b.trace")))
}
group() { # 說明 ELF…
    local what="$1" bad=0 n=0 e; shift
    LINES_SAME=0
    for e in "$@"; do n=$((n + 1)); compare "$e" || bad=$((bad + 1)); done
    if [[ "$bad" == 0 && "$n" -gt 0 && "$LINES_SAME" -gt 0 ]]; then
        pass "$what $n 支：輸出、結束碼、逐指令紀錄（$LINES_SAME 行）都相同"
    else
        fail "$what：$n 支裡有 $bad 支不同"
    fi
}

mapfile -t official < "$LIST"
group "官方測試" "${official[@]}"
apps=()
for a in crc32 sort matmul; do for o in O0 O2; do apps+=("$FW/$a-$o.elf"); done; done
group "C 程式" "${apps[@]}"

# 逾時、讀不到的檔案、錯的參數：說的話與結束碼也一樣。
if compare "$FW/crc32-O2.elf" --max-insns 1000 && [[ "$(cat "$WORK/b.rc")" == 1 ]] && grep -q TIMEOUT "$WORK/b.err"; then
    pass "步數用完：同一條指令停下、同樣的訊息"; else fail "步數用完：$(cat "$WORK/b.err")"; fi
run_one a "$BX" "$WORK/none.elf"; run_one b "$TLM" "$WORK/none.elf"
if cmp -s "$WORK/a.err" "$WORK/b.err" && [[ "$(cat "$WORK/a.rc") $(cat "$WORK/b.rc")" == "2 2" ]]; then
    pass "檔案不存在：同樣的訊息、結束碼 2"; else fail "檔案不存在：$(cat "$WORK/b.err")"; fi
bad=""
for args in "--max-insns -1" "--max-insns 5 --max-insns 9" "--stats --stats" "--trace" "--nope"; do
    for bin in "$BX" "$TLM"; do
        rc=0; "$bin" run "$FW/crc32-O2.elf" $args > /dev/null 2>&1 || rc=$?
        [[ "$rc" == 2 ]] || bad+="$(basename "$bin") $args：結束碼 $rc；"
    done
done
if [[ -z "$bad" ]]; then pass "錯的參數、同一個選項給兩次：都是結束碼 2"; else fail "錯的參數：$bad"; fi

echo "$PASSED 個通過、$FAILED 個失敗"
[[ "$FAILED" == 0 ]]
