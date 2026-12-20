#!/usr/bin/env bash
# tests/test_run_riscv_tests.sh — scripts/run_riscv_tests.sh 與 bitexact run 的行為測試。
#
# 用 riscv-tests 自己的環境（env/p 的 riscv_test.h、link.ld、test_macros.h）寫三個小測試：
# 一個通過、一個在第 3 項失敗、一個永遠不寫 tohost；確認腳本的結束碼與輸出指得出是誰、第幾項。
#
# 用法：tests/test_run_riscv_tests.sh <bitexact 執行檔>
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SCRIPT="$ROOT/scripts/run_riscv_tests.sh"
ENV="$ROOT/third_party/riscv-tests/env/p"
MACROS="$ROOT/third_party/riscv-tests/isa/macros/scalar"
[[ $# -eq 1 ]] || { echo "用法：tests/test_run_riscv_tests.sh <bitexact 執行檔>" >&2; exit 2; }
BITEXACT="$1"
[[ -x "$BITEXACT" ]] || { echo "無法量測：找不到 $BITEXACT" >&2; exit 2; }
[[ -f "$ENV/riscv_test.h" ]] || { echo "無法量測：riscv-tests 子模組是空的" >&2; exit 2; }

PASSED=0
FAILED=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# build <名字> <RVTEST_CODE_BEGIN 和 RVTEST_CODE_END 之間的程式>：用 riscv-tests 的環境編成 ELF。
build() {
    local name="$1" body="$2" dir="$3"
    mkdir -p "$dir"
    cat > "$WORK/$name.S" <<ASM
#include "riscv_test.h"
#include "test_macros.h"
RVTEST_RV32U
RVTEST_CODE_BEGIN
$body
RVTEST_CODE_END
  .data
RVTEST_DATA_BEGIN
  TEST_DATA
RVTEST_DATA_END
ASM
    riscv64-unknown-elf-gcc -march=rv32i_zicsr -mabi=ilp32 -static -mcmodel=medany -nostdlib \
        -nostartfiles -I"$ENV" -I"$MACROS" -T"$ENV/link.ld" "$WORK/$name.S" -o "$dir/$name"
}

# run_case <描述> <期待的結束碼> <輸出要包含的文字（grep -E，| 分隔多個）> <參數...>
run_case() {
    local desc="$1" want="$2" patterns="$3"
    shift 3
    local out rc=0 ok=1 p
    out="$(bash "$SCRIPT" "$@" 2>&1)" || rc=$?
    [[ "$rc" == "$want" ]] || ok=0
    IFS='|' read -ra pats <<<"$patterns"
    for p in "${pats[@]}"; do
        [[ -z "$p" ]] && continue
        grep -qE -- "$p" <<<"$out" || { ok=0; echo "  輸出缺少：$p"; }
    done
    if [[ "$ok" == 1 ]]; then
        echo "PASS  $desc"
        PASSED=$((PASSED + 1))
    else
        echo "FAIL  $desc（結束碼 $rc，期待 $want）"
        sed 's/^/    | /' <<<"$out"
        FAILED=$((FAILED + 1))
    fi
}

MIX="$WORK/mix"
build pass 'TEST_CASE(2, x1, 5, li x1, 5)
  TEST_PASSFAIL' "$MIX"
build fail_at_3 'TEST_CASE(2, x1, 1, li x1, 1)
  TEST_CASE(3, x1, 2, li x1, 3)
  TEST_PASSFAIL' "$MIX"
build loop '1: j 1b' "$MIX"
ONLY_PASS="$WORK/only_pass"
mkdir -p "$ONLY_PASS"
cp "$MIX/pass" "$ONLY_PASS/"
NOT_ELF="$WORK/not_elf"
mkdir -p "$NOT_ELF"
echo "hello" > "$NOT_ELF/hello.txt"

run_case "三個測試：一過、一失敗、一逾時 → 結束碼 1" 1 \
    "^PASS +pass|^FAIL +fail_at_3：第 3 項|^TIMEOUT +loop：跑了 5000 步|通過 1、失敗 2" \
    --bitexact "$BITEXACT" --elf-dir "$MIX" --max-insns 5000
run_case "只有通過的測試 → 結束碼 0" 0 "通過 1、失敗 0" \
    --bitexact "$BITEXACT" --elf-dir "$ONLY_PASS"
run_case "不是 ELF → 結束碼 2" 2 "回傳 2" --bitexact "$BITEXACT" --elf-dir "$NOT_ELF"
run_case "沒有 --bitexact → 結束碼 2" 2 "要用 --bitexact" --elf-dir "$MIX"
run_case "bitexact 不存在 → 結束碼 2" 2 "找不到可執行" --bitexact "$WORK/nope" --elf-dir "$MIX"
run_case "--max-insns 不是正整數 → 結束碼 2" 2 "正整數" \
    --bitexact "$BITEXACT" --elf-dir "$MIX" --max-insns 0
run_case "不認得的參數 → 結束碼 2" 2 "不認得的參數" --bogus
rc=0
"$BITEXACT" run "$MIX/pass" --max-insns -1 >/dev/null 2>&1 || rc=$?
if [[ "$rc" == 2 ]]; then
    echo "PASS  bitexact run --max-insns -1 → 結束碼 2"; PASSED=$((PASSED + 1))
else
    echo "FAIL  bitexact run --max-insns -1 → 結束碼 $rc，期待 2（strtoull 會把 -1 變成 2^64 - 1）"
    FAILED=$((FAILED + 1))
fi

# bitexact run 本身：失敗時印出第一次 trap（loop 在開機時會 trap 過一次：mnstatus 不存在）。
rc=0
out="$("$BITEXACT" run "$MIX/loop" --max-insns 300 2>&1)" || rc=$?
if [[ "$rc" == 1 ]] && grep -q "第一次 trap：pc=0x8" <<<"$out"; then
    echo "PASS  bitexact run 逾時時印出第一次 trap"; PASSED=$((PASSED + 1))
else
    echo "FAIL  bitexact run 逾時時印出第一次 trap（結束碼 $rc）"; sed 's/^/    | /' <<<"$out"; FAILED=$((FAILED + 1))
fi
rc=0
"$BITEXACT" run >/dev/null 2>&1 || rc=$?
if [[ "$rc" == 2 ]]; then
    echo "PASS  bitexact run 少了檔名 → 結束碼 2"; PASSED=$((PASSED + 1))
else
    echo "FAIL  bitexact run 少了檔名 → 結束碼 $rc，期待 2"; FAILED=$((FAILED + 1))
fi

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
