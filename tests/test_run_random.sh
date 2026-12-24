#!/usr/bin/env bash
# tests/test_run_random.sh — scripts/run_random.sh 的行為測試：相同時回報 0；有一支不同時留下種子與程式。
#
# 「不同」用一個假的 bitexact 做：照常執行，但種子 5 的那一支，紀錄裡第 k 條寫暫存器的值被改掉。需要 Spike。
# 用法：tests/test_run_random.sh <bitexact 執行檔>
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SCRIPT="$ROOT/scripts/run_random.sh"
[[ $# -eq 1 ]] || { echo "用法：tests/test_run_random.sh <bitexact 執行檔>" >&2; exit 2; }
BITEXACT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
[[ -x "$BITEXACT" ]] || { echo "無法量測：找不到 $BITEXACT" >&2; exit 2; }
command -v spike >/dev/null 2>&1 || { echo "無法量測：找不到 spike" >&2; exit 2; }

PASSED=0
FAILED=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# check <描述> <期待的結束碼> <輸出要包含的樣式（| 分隔）> <命令...>
check() {
    local desc="$1" want="$2" patterns="$3"
    shift 3
    local out rc=0 ok=1 p
    out="$("$@" 2>&1)" || rc=$?
    [[ "$rc" == "$want" ]] || ok=0
    IFS='|' read -ra pats <<<"$patterns"
    for p in "${pats[@]}"; do
        grep -qE -- "$p" <<<"$out" || { ok=0; echo "  輸出缺少：$p"; }
    done
    if [[ "$ok" == 1 ]]; then
        echo "PASS  $desc"; PASSED=$((PASSED + 1))
    else
        echo "FAIL  $desc（結束碼 $rc，期待 $want）"; sed 's/^/    | /' <<<"$out"; FAILED=$((FAILED + 1))
    fi
}

cat > "$WORK/bad_bitexact" <<SH
#!/usr/bin/env bash
rc=0; "$BITEXACT" "\$@" || rc=\$?
[[ "\$*" == *seed5.elf* || "\$*" == */p.elf* ]] || exit \$rc
while [[ \$# -gt 0 ]]; do [[ "\$1" == --trace ]] && trace="\$2"; shift; done
python3 - "\$trace" <<'PY'
import re, sys
lines = open(sys.argv[1]).read().splitlines(True)
hits = [i for i, l in enumerate(lines) if re.search(r" x\d+ +0x", l)]
i = hits[99]
lines[i] = re.sub(r"( x\d+ +0x)[0-9a-f]{8}", r"\g<1>deadbeef", lines[i], count=1)
open(sys.argv[1], "w").write("".join(lines))
PY
exit \$rc
SH
chmod +x "$WORK/bad_bitexact"

check "8 支都和 Spike 相同 → 0" 0 "相同 8、不同 0（共 8 支）" \
    "$SCRIPT" --bitexact "$BITEXACT" --count 8 --seed 1 --keep "$WORK/k1"
check "都相同時不留東西" 0 "^沒有$" bash -c "test ! -e '$WORK/k1' && echo 沒有"
check "種子 5 被改壞 → 1，說得出是哪個種子、第幾支、哪個值、怎麼重現" 1 \
    "DIFF +種子 5（第 3 支|0xdeadbeef|--seed 5 --count 1 --length 200 --weight csr=9|縮短：[0-9]+ 條 → [0-9]+ 條|相同 7、不同 1" \
    "$SCRIPT" --bitexact "$WORK/bad_bitexact" --count 8 --seed 3 --length 200 --weight csr=9 --keep "$WORK/k2"
check "留下程式、ELF 與兩邊的紀錄" 0 "seed5.S|seed5.elf|seed5.elf.ours.log|seed5.elf.spike.log" ls "$WORK/k2"
check "留下的程式就是那個種子產生的那一支" 0 "^相同$" bash -c \
    "python3 '$ROOT/scripts/gen_random_rv32.py' --seed 5 --length 200 --weight csr=9 | cmp - '$WORK/k2/seed5.S' && echo 相同"
# 每個例外讓 Spike 的步數上限少算 5000：全是例外的程式也要比到最後（scripts/diff_spike.sh 的 --spike-insns）
check "例外很多的程式也比到結尾" 0 "相同 2、不同 0" \
    "$SCRIPT" --bitexact "$BITEXACT" --count 2 --weight exception=200 --keep "$WORK/k3"
check "很長、例外又多的程式：上限跟著 --length 放大，不會誤報成不同" 0 "相同 1、不同 0" \
    "$SCRIPT" --bitexact "$BITEXACT" --count 1 --length 1500 --weight exception=400 --keep "$WORK/k3"

# 沒有寫 tohost 的外框：兩邊都跑到上限。程式應該結束而沒有結束，不能當成「相同」。
mkdir -p "$WORK/repo"; cp -r "$ROOT/scripts" "$ROOT/test" "$WORK/repo/" 2>/dev/null
sed -i 's/^    sw    t0, 0(t1) .*/    nop/' "$WORK/repo/test/asm/random_env.S"
check "程式沒有結束 → 2，不能算相同" 2 "沒有結束|種子 1" \
    "$WORK/repo/scripts/run_random.sh" --bitexact "$BITEXACT" --count 1 --length 5 --keep "$WORK/k4"
# 種子 5 真的不同、種子 6 比不了：兩件事都要說。
cat > "$WORK/half_bitexact" <<SH
#!/usr/bin/env bash
[[ "\$*" != *seed6.elf* ]] || { echo "載入失敗" >&2; exit 2; }
exec "$WORK/bad_bitexact" "\$@"
SH
chmod +x "$WORK/half_bitexact"
check "一支比不了，也不能蓋掉另一支的分歧" 2 "DIFF +種子 5|1 支比不了，第一支是種子 6|不同 1" \
    "$SCRIPT" --bitexact "$WORK/half_bitexact" --count 4 --seed 4 --keep "$WORK/k5"
check "（上一項）分歧的程式留下來了" 0 "seed5.S" ls "$WORK/k5"
check "--seed 大到加法會溢位 → 2" 2 "18 位數" "$SCRIPT" --bitexact "$BITEXACT" --count 2 --seed 9223372036854775807
check "權重寫錯 → 2" 2 "無法比對.*種子 1|nosuch" "$SCRIPT" --bitexact "$BITEXACT" --count 1 --weight nosuch=1
check "--count 0 → 2" 2 "正整數" "$SCRIPT" --bitexact "$BITEXACT" --count 0
check "沒有 --bitexact → 2" 2 "--bitexact" "$SCRIPT" --count 1

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
