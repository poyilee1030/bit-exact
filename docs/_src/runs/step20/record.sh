#!/usr/bin/env bash
# 重錄第二十章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step20/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。要有 Verilator 與 Spike
# （export PATH=$HOME/.local/verilator/bin:$HOME/.local/spike/bin:$PATH）。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step20

save() {
    local name="$1" want="$2" got="$3"
    if [[ "$got" != "$want" ]]; then
        echo "錄 $name 失敗：結束碼 $got，預期 $want（輸出留在 $OUT/$name.tmp）" >&2
        exit 1
    fi
    mv "$OUT/$name.tmp" "$OUT/$name"
}

{
cmake -S . -B build/dev -G Ninja > /dev/null &&
cmake --build build/dev > /dev/null &&
./build/dev/test/rtl/bitexact_rtl_tests --gtest_print_time=0
} > $OUT/rtl_tests.txt.tmp 2>&1
save rtl_tests.txt 0 $?

{
V=build/dev/rtl/CMakeFiles/bitexact_rtl.dir/Vsat_clamp.dir
ls $V/Vsat_clamp.h $V/Vsat_clamp.cpp
grep -E '^    VL_(IN|OUT)' $V/Vsat_clamp.h
grep -E '^    (void eval\(\)|explicit Vsat_clamp)' $V/Vsat_clamp.h
} > $OUT/generated.txt.tmp 2>&1
save generated.txt 0 $?

{
./build/dev/test/rtl/bitexact_rtl_tests --gtest_filter='SatClamp.*' --gtest_print_time=0 | grep OK
} > $OUT/sat_clamp.txt.tmp 2>&1
save sat_clamp.txt 0 $?

{
./build/dev/test/rtl/bitexact_rtl_tests --gtest_filter='SkewDelay.*' --gtest_print_time=0 | grep OK
} > $OUT/skew_delay.txt.tmp 2>&1
save skew_delay.txt 0 $?

{
bash docs/examples/step20/blocking.sh
} > $OUT/blocking.txt.tmp 2>&1
save blocking.txt 0 $?

{
bash docs/examples/step20/waves.sh
} > $OUT/waves.txt.tmp 2>&1
save waves.txt 0 $?

{
scripts/regress.sh --quick --only rtl-lint,build-gcc,rtl-unit | grep -E '^(PASS|FAIL|通過)'
} > $OUT/regress.txt.tmp 2>&1
save regress.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
