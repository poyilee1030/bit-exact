#!/usr/bin/env bash
# tests/test_nightly_random.sh — scripts/nightly_random.sh 的測試（Step 30）：種子由日期決定、失敗時說得出怎麼重跑。
#
# 用法：tests/test_nightly_random.sh <bitexact>
# RTL 那一半用假的測試程式：這裡測的是腳本，不是 RTL。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ $# -eq 1 && -x "$1" ]] || { echo "用法：tests/test_nightly_random.sh <bitexact>" >&2; exit 2; }
BITEXACT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
PASSED=0; FAILED=0

check() {  # check <說明> <結束碼> <要出現的，用 | 分開> <命令…>
    local desc="$1" want="$2" patterns="$3" out rc=0 ok=1 p
    shift 3
    out="$("$@" 2>&1)" || rc=$?
    [[ "$rc" == "$want" ]] || ok=0
    while IFS= read -r p; do grep -qE -- "$p" <<<"$out" || ok=0; done < <(tr '|' '\n' <<<"$patterns")
    if [[ "$ok" == 1 ]]; then
        echo "PASS  $desc"; PASSED=$((PASSED + 1))
    else
        echo "FAIL  $desc（結束碼 $rc，要 $want；要出現 $patterns）"; sed 's/^/    | /' <<<"$out" | head -n 20; FAILED=$((FAILED + 1))
    fi
}
fake() {  # fake <檔名> <內容>：假的 bitexact_rtl_tests
    printf '#!/usr/bin/env bash\n%s\n' "$2" > "$WORK/$1"; chmod +x "$WORK/$1"
}
fake good 'echo "$BITEXACT_RTL_FIRST $BITEXACT_RTL_LAYERS" >> "'"$WORK"'/asked"; echo "隨機 $BITEXACT_RTL_LAYERS 層（種子 $BITEXACT_RTL_FIRST 起）：conv2d 3；10 個週期"'
fake bad 'echo "第一個不同：種子 2027010200000004：累加值"; echo "  縮短：conv2d"; exit 1'
fake crash 'echo "Segmentation fault"; exit 139'
fake empty 'echo "0 tests"; exit 0'
night() { bash "$ROOT/scripts/nightly_random.sh" --day 20270102 --minutes 0 --programs 2 --layers 7 --bitexact "$BITEXACT" --keep "$WORK/keep" "$@"; }

check "都相同 → 0，說跑了多少" 0 "種子從 2027010200000000|2 支程式（[1-9][0-9]* 條指令）、7 個隨機層（10 個 NPU 週期）" night --rtl-tests "$WORK/good"
check "隨機層的種子也從日期開始" 0 "^2027010200000000 7$" cat "$WORK/asked"
check "隨機層有不同 → 1，印出種子、縮短後的、怎麼重跑" 1 "種子 2027010200000004|縮短：conv2d|--day 20270102 --run 0 --minutes 0 --programs 2 --layers 7" \
    night --rtl-tests "$WORK/bad"
check "測試程式當掉 → 2，不是「有不同」" 2 "Segmentation" night --rtl-tests "$WORK/crash"
check "測試程式一層都沒跑 → 2" 2 "0 tests" night --rtl-tests "$WORK/empty"
fake sim 'rc=0; "'"$BITEXACT"'" "$@" || rc=$?
while [[ $# -gt 0 ]]; do [[ "$1" == --trace ]] && sed -i -E "0,/ x5  0x[0-9a-f]{8}/s// x5  0xdeadbeef/" "$2"; shift; done; exit $rc'
check "指令程式有不同 → 1，隨機層就不跑了" 1 "DIFF +種子 2027010200000000|縮短：|相同的：0 支程式" \
    bash "$ROOT/scripts/nightly_random.sh" --day 20270102 --minutes 0 --programs 2 --layers 7 --bitexact "$WORK/sim" --rtl-tests "$WORK/good" --keep "$WORK/keep"
check "同一天的第二次 → 另一批種子" 0 "種子從 2027010207000000" night --rtl-tests "$WORK/good" --run 7
check "分鐘前面有 0（bash 會當成八進位）→ 2，不是「有不同」" 2 "minutes" night --minutes 08
check "--run 太大 → 2" 2 "0 到 99" night --run 100
check "日期寫錯 → 2" 2 "YYYYMMDD" night --day 1224
check "不認得的參數 → 2" 2 "不認得" night --nosuch 1
echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
