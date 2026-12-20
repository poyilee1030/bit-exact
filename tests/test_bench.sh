#!/usr/bin/env bash
# tests/test_bench.sh — bitexact run --stats 與 scripts/bench.sh。
#
# 用法：tests/test_bench.sh <bitexact 執行檔> <fw 建置目錄（有 bench-O2.elf、host_bench）>
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SCRIPT="$ROOT/scripts/bench.sh"
[[ $# -eq 2 ]] || { echo "用法：tests/test_bench.sh <bitexact> <fw 建置目錄>" >&2; exit 2; }
BITEXACT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
FW="$(cd "$2" && pwd)"
[[ -x "$BITEXACT" ]] || { echo "無法量測：找不到 $BITEXACT" >&2; exit 2; }
[[ -f "$FW/bench-O2.elf" && -x "$FW/host_bench" ]] || { echo "無法量測：$FW 裡沒有 bench-O2.elf／host_bench（先建置）" >&2; exit 2; }

PASSED=0
FAILED=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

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

# 用受測的那一份建置裡的 ELF（回歸跑的是 build/regress-<cc>，不是 build/dev）。
ELF="$(dirname "$FW")/test/asm/console_hello.elf"
[[ -f "$ELF" ]] || { echo "無法量測：找不到 $ELF（先建置）" >&2; exit 2; }

# --stats：狀態行之後多一行 STATS，指令數和 PASS 那一行的步數相同；選項順序不拘、不能給兩次。
check "--stats 印出指令數、秒數、MIPS 與解碼快取" 0 "^PASS .*（12 步）|^STATS +12 條指令、[0-9]+\.[0-9]{3} 秒、|^STATS +解碼快取命中 [0-9]+ 次、沒命中 [0-9]+ 次" \
    "$BITEXACT" run "$ELF" --stats
check "--stats 可以放在其他選項前後" 0 "^STATS +12 條指令" \
    "$BITEXACT" run "$ELF" --stats --max-insns 100
check "--stats 給兩次 → 2" 2 "用法" "$BITEXACT" run "$ELF" --stats --stats
check "--no-decode-cache：結果一樣、快取沒有命中" 0 "^PASS .*（12 步）|快取命中 0 次、沒命中 0 次（快取關著" \
    "$BITEXACT" run "$ELF" --no-decode-cache --stats
check "--no-decode-cache 給兩次 → 2" 2 "用法" "$BITEXACT" run "$ELF" --no-decode-cache --no-decode-cache
check "--stats 和 --trace 一起用：提醒時間包含寫紀錄" 0 "^STATS +12 條指令|時間包含寫逐指令紀錄" \
    "$BITEXACT" run "$ELF" --trace "$WORK/t.log" --stats
check "沒有 --stats 就不印" 0 "^PASS" bash -c "! '$BITEXACT' run '$ELF' 2>&1 | grep -q STATS && '$BITEXACT' run '$ELF'"

# 假的 bitexact：照常印出 bench 的輸出，STATS 的 MIPS 依序取自 mips.txt 的每一行。
expected="$("$FW/host_bench")"
make_fake() {  # $1 = 檔名，$2 = 一行一個 MIPS，$3 = 印的輸出
    printf '%s\n' $2 > "$WORK/$1.mips"
    cat > "$WORK/$1" <<SH
#!/usr/bin/env bash
n=\$(( \$(cat "$WORK/$1.count" 2>/dev/null || echo 0) + 1 )); echo \$n > "$WORK/$1.count"
m=\$(sed -n "\${n}p" "$WORK/$1.mips")
echo "$3"
echo "PASS     \$2（48000000 步）" >&2
echo "STATS    48000000 條指令、1.000 秒、\$m MIPS" >&2
SH
    chmod +x "$WORK/$1"
}

make_fake fake5 "40.00 50.00 45.00 41.00 49.00" "$expected"
check "5 次取中位數，印出最快與最慢差幾 %" 0 \
    "第 1 次：40.00 MIPS|第 5 次：49.00 MIPS|中位數 45.00 MIPS|最快與最慢差 22\.2 %（5 次）" \
    bash "$SCRIPT" --bitexact "$WORK/fake5" --fw-dir "$FW"
make_fake fake3 "30.00 10.00 20.00" "$expected"
check "--runs 3：取排序後中間那一個" 0 "中位數 20.00 MIPS|最快與最慢差 100\.0 %（3 次）" \
    bash "$SCRIPT" --bitexact "$WORK/fake3" --fw-dir "$FW" --runs 3
make_fake wrong "40.00 40.00 40.00 40.00 40.00" "bench: 0xdeadbeef"
check "輸出和 x86 版不同 → 1（變快但算錯不算數）" 1 "輸出和 x86 版不同" \
    bash "$SCRIPT" --bitexact "$WORK/wrong" --fw-dir "$FW"
cat > "$WORK/failing" <<'SH'
#!/usr/bin/env bash
echo "TIMEOUT  $2：跑了 5 步還沒寫 tohost" >&2
exit 1
SH
chmod +x "$WORK/failing"
check "程式沒有通過 → 1" 1 "TIMEOUT" bash "$SCRIPT" --bitexact "$WORK/failing" --fw-dir "$FW" --runs 1
# 真的 bitexact 跑 4800 萬條指令在 Debug（sanitizer）建置下要二十秒：腳本本身的測試改用一個
# 小的「假 fw 目錄」，把 crc32 當成 bench（bench.sh 只認檔名）。
mkdir -p "$WORK/smallfw"
cp "$FW/crc32-O2.elf" "$WORK/smallfw/bench-O2.elf"
ln -s "$FW/host_crc32" "$WORK/smallfw/host_bench"

# bench.sh --no-decode-cache：原樣交給 bitexact run（量「沒有快取」的基線用）。
cat > "$WORK/argspy" <<SH
#!/usr/bin/env bash
echo "\$*" >> "$WORK/argspy.log"
"$BITEXACT" "\$@"
SH
chmod +x "$WORK/argspy"
check "bench.sh --no-decode-cache 交給 bitexact run" 0 "中位數" \
    bash "$SCRIPT" --bitexact "$WORK/argspy" --fw-dir "$WORK/smallfw" --runs 1 --no-decode-cache
check "（上一個情境）bitexact 收到 --no-decode-cache" 0 "" grep -q -- "--stats --no-decode-cache" "$WORK/argspy.log"
check "沒有 --fw-dir → 2" 2 "用法" bash "$SCRIPT" --bitexact "$BITEXACT"
check "--runs 不是正整數 → 2" 2 "用法" bash "$SCRIPT" --bitexact "$BITEXACT" --fw-dir "$FW" --runs 0
check "真的 bitexact 跑一次 → 0" 0 "第 1 次：[0-9]+\.[0-9]{2} MIPS|中位數" \
    bash "$SCRIPT" --bitexact "$BITEXACT" --fw-dir "$WORK/smallfw" --runs 1

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
