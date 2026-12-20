#!/usr/bin/env bash
# 重錄第十章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step10/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
# 速度的數字（MIPS、秒、perf 的百分比）每台機器、每次都不一樣；入庫的是 Claude 的雲端開發機那一次。
set -uo pipefail
OUT=docs/_src/runs/step10

# 先確認工具都在：perf（docs/setup.md 第 7 節），以及後面幾段要用的 build/dev。
PERF_BIN="$(ls /usr/lib/linux-tools/*/perf 2>/dev/null | head -1)"
[[ -x "$PERF_BIN" ]] || { echo "找不到 perf（docs/setup.md 第 7 節）" >&2; exit 2; }
cmake -S . -B build/dev -G Ninja > /dev/null && cmake --build build/dev > /dev/null ||
    { echo "build/dev 建置失敗" >&2; exit 2; }

save() {
    local name="$1" want="$2" got="$3"
    if [[ "$got" != "$want" ]]; then
        echo "錄 $name 失敗：結束碼 $got，預期 $want（輸出留在 $OUT/$name.tmp）" >&2
        exit 1
    fi
    mv "$OUT/$name.tmp" "$OUT/$name"
}

{
cmake -S . -B build/rel -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo > /dev/null &&
cmake --build build/rel > /dev/null &&
build/rel/bitexact run build/rel/fw/bench-O2.elf --max-insns 1000000000 --stats
} > $OUT/stats_bench.txt.tmp 2>&1
save stats_bench.txt 0 $?

{
scripts/bench.sh --bitexact build/rel/bitexact --fw-dir build/rel/fw --no-decode-cache
} > $OUT/bench_before.txt.tmp 2>&1
save bench_before.txt 0 $?

{
scripts/bench.sh --bitexact build/rel/bitexact --fw-dir build/rel/fw
} > $OUT/bench_after.txt.tmp 2>&1
save bench_after.txt 0 $?

{
PERF="$(ls /usr/lib/linux-tools/*/perf | head -1)"
"$PERF" record -q -e cpu-clock -F 2000 -o /tmp/before.data \
    build/rel/bitexact run build/rel/fw/bench-O2.elf --max-insns 1000000000 --no-decode-cache > /dev/null 2>&1
"$PERF" report -i /tmp/before.data --stdio --fields overhead,sym 2>/dev/null | grep -E '^ +[0-9]' | head -6
} > $OUT/perf_before.txt.tmp 2>&1
# 管線的結束碼是最後的 head 的：另外確認真的有 6 行（perf 失敗時是空的）。
rc=$?; [[ "$(wc -l < $OUT/perf_before.txt.tmp)" == 6 ]] || rc=1
save perf_before.txt 0 $rc

{
PERF="$(ls /usr/lib/linux-tools/*/perf | head -1)"
"$PERF" record -q -e cpu-clock -F 2000 -o /tmp/after.data \
    build/rel/bitexact run build/rel/fw/bench-O2.elf --max-insns 1000000000 > /dev/null 2>&1
"$PERF" report -i /tmp/after.data --stdio --fields overhead,sym 2>/dev/null | grep -E '^ +[0-9]' | head -6
} > $OUT/perf_after.txt.tmp 2>&1
# 管線的結束碼是最後的 head 的：另外確認真的有 6 行（perf 失敗時是空的）。
rc=$?; [[ "$(wc -l < $OUT/perf_after.txt.tmp)" == 6 ]] || rc=1
save perf_after.txt 0 $rc

{
bash docs/examples/step10/pc_keyed_cache.sh
} > $OUT/pc_keyed.txt.tmp 2>&1
save pc_keyed.txt 0 $?

{
scripts/diff_spike.sh --bitexact build/dev/bitexact build/dev/test/asm/selfmod.elf
} > $OUT/selfmod_spike.txt.tmp 2>&1
save selfmod_spike.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='DecodeCache*:Stats*' --gtest_brief=1 &&
tests/test_bench.sh build/dev/bitexact build/dev/fw
} > $OUT/tests_step10.txt.tmp 2>&1
save tests_step10.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
