#!/usr/bin/env bash
# tests/test_diff_spike.sh — scripts/diff_spike.sh 與 bitexact run --trace 的行為測試。
#
# 用 riscv-tests 的環境自己寫兩個小測試（一過、第 3 項失敗），另外用一個「把紀錄改壞」的假 bitexact
# 確認分歧真的會被抓到、位置說得對。需要 Spike。
#
# 用法：tests/test_diff_spike.sh <bitexact 執行檔>
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SCRIPT="$ROOT/scripts/diff_spike.sh"
ENV="$ROOT/third_party/riscv-tests/env/p"
MACROS="$ROOT/third_party/riscv-tests/isa/macros/scalar"

[[ $# -eq 1 ]] || { echo "用法：tests/test_diff_spike.sh <bitexact 執行檔>" >&2; exit 2; }
BITEXACT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
[[ -x "$BITEXACT" ]] || { echo "無法量測：找不到 $BITEXACT" >&2; exit 2; }
[[ -f "$ENV/riscv_test.h" ]] || { echo "無法量測：riscv-tests 子模組是空的" >&2; exit 2; }
command -v spike >/dev/null 2>&1 || { echo "無法量測：找不到 spike" >&2; exit 2; }

PASSED=0
FAILED=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

build() {
    local name="$1" body="$2"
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
        -nostartfiles -I"$ENV" -I"$MACROS" -T"$ENV/link.ld" "$WORK/$name.S" -o "$WORK/$name"
}

# check <描述> <期待的結束碼> <輸出要包含的文字（grep -E，| 分隔）> <命令...>
check() {
    local desc="$1" want="$2" patterns="$3"
    shift 3
    local out rc=0 ok=1 p
    out="$("$@" 2>&1)" || rc=$?
    [[ "$rc" == "$want" ]] || ok=0
    IFS='|' read -ra pats <<<"$patterns"
    for p in "${pats[@]}"; do
        [[ -z "$p" ]] && continue
        grep -qE -- "$p" <<<"$out" || { ok=0; echo "  輸出缺少：$p"; }
    done
    if [[ "$ok" == 1 ]]; then
        echo "PASS  $desc"; PASSED=$((PASSED + 1))
    else
        echo "FAIL  $desc（結束碼 $rc，期待 $want）"; sed 's/^/    | /' <<<"$out"; FAILED=$((FAILED + 1))
    fi
}

build pass 'TEST_CASE(2, x1, 5, li x1, 5)
  TEST_PASSFAIL'
build fail_at_3 'TEST_CASE(2, x1, 1, li x1, 1)
  TEST_CASE(3, x1, 2, li x1, 3)
  TEST_PASSFAIL'
echo "hello" > "$WORK/hello.txt"

# 假的 bitexact：照常執行，但把紀錄裡第 30 條有寫暫存器的指令的值改成 0xdeadbeef。
cat > "$WORK/bad_bitexact" <<SH
#!/usr/bin/env bash
rc=0; "$BITEXACT" "\$@" || rc=\$?
while [[ \$# -gt 0 ]]; do [[ "\$1" == --trace ]] && trace="\$2"; shift; done
python3 - "\$trace" <<'PY'
import re, sys
lines = open(sys.argv[1]).read().splitlines(True)
n = 0
for i, l in enumerate(lines):
    if re.search(r" x\d+ +0x", l):
        n += 1
        if n == 30:
            lines[i] = re.sub(r"( x\d+ +0x)[0-9a-f]{8}", r"\g<1>deadbeef", l, count=1)
            break
open(sys.argv[1], "w").write("".join(lines))
PY
exit \$rc
SH
chmod +x "$WORK/bad_bitexact"

check "兩個都和 Spike 相同（失敗的測試也一樣：兩邊在同一個地方失敗）→ 0" 0 \
    "SAME +pass|SAME +fail_at_3|相同 2、不同 0" \
    bash "$SCRIPT" --bitexact "$BITEXACT" "$WORK/pass" "$WORK/fail_at_3"
check "紀錄被改壞 → 1，指出第幾條與兩邊的值" 1 "DIFF +pass|0xdeadbeef|不同 1" \
    bash "$SCRIPT" --bitexact "$WORK/bad_bitexact" "$WORK/pass"
check "--keep 留下兩邊的紀錄" 0 "" \
    bash -c "bash '$SCRIPT' --bitexact '$BITEXACT' --keep '$WORK/keep' '$WORK/pass' >/dev/null &&
             test -s '$WORK/keep/pass.ours.log' && test -s '$WORK/keep/pass.spike.log'"
check "不是 ELF → 2" 2 "無法比對" bash "$SCRIPT" --bitexact "$BITEXACT" "$WORK/hello.txt"
check "沒有 --bitexact → 2" 2 "--bitexact" bash "$SCRIPT" "$WORK/pass"
check "沒有 ELF → 2" 2 "沒有給 ELF" bash "$SCRIPT" --bitexact "$BITEXACT"

# bitexact run --trace 本身
check "--trace 寫不進去 → 2" 2 "無法寫入紀錄檔" \
    "$BITEXACT" run "$WORK/pass" --trace /nonexistent-dir/x.log
check "--trace 寫到一半失敗（/dev/full）→ 2" 2 "寫入紀錄檔.*失敗" \
    "$BITEXACT" run "$WORK/pass" --trace /dev/full
check "兩個 ELF 同名也各自留下紀錄" 0 "" \
    bash -c "mkdir -p '$WORK/a' '$WORK/b' && cp '$WORK/pass' '$WORK/a/t' && cp '$WORK/fail_at_3' '$WORK/b/t' &&
             bash '$SCRIPT' --bitexact '$BITEXACT' --keep '$WORK/keep2' '$WORK/a/t' '$WORK/b/t' >/dev/null &&
             test \$(ls '$WORK/keep2' | wc -l) -eq 4"
check "--trace 給兩次 → 2" 2 "用法" \
    "$BITEXACT" run "$WORK/pass" --trace "$WORK/a.log" --trace "$WORK/b.log"
check "--trace 後面沒有檔名 → 2" 2 "用法" "$BITEXACT" run "$WORK/pass" --trace
check "--trace 和 --max-insns 順序不拘 → 0" 0 "PASS" \
    "$BITEXACT" run "$WORK/pass" --trace "$WORK/c.log" --max-insns 1000

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
