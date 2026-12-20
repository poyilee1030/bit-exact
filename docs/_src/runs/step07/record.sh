#!/usr/bin/env bash
# 重錄第七章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step07/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step07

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
scripts/run_riscv_tests.sh --bitexact build/dev/bitexact > /dev/null &&
scripts/diff_spike.sh --bitexact build/dev/bitexact --from-list build/riscv-tests/tests.list
} > $OUT/diff_all.txt.tmp 2>&1
save diff_all.txt 0 $?

{
mkdir -p /tmp/step07 &&
spike --isa=rv32i_zicsr_zicntr --priv=m --triggers=0 --log-commits \
    build/riscv-tests/rv32ui-p-sw 2> /tmp/step07/sw.spike.log &&
head -n 8 /tmp/step07/sw.spike.log
} > $OUT/spike_head.txt.tmp 2>&1
save spike_head.txt 0 $?

{
mkdir -p /tmp/step07 &&
build/dev/bitexact run build/riscv-tests/rv32ui-p-sw --trace /tmp/step07/sw.log &&
head -n 2 /tmp/step07/sw.log &&
grep -m 3 ' mem ' /tmp/step07/sw.log
} > $OUT/ours_sw.txt.tmp 2>&1
save ours_sw.txt 0 $?

{
bash docs/examples/step07/mutate_sra.sh
} > $OUT/mutate_sra.txt.tmp 2>&1
save mutate_sra.txt 1 $?

{
./build/dev/test/bitexact_tests --gtest_filter='Trace*:Commit*:CsrFile.Trigger*:CsrFile.Mstatush*:CsrFile.Mcount*:System.Trace*' \
    --gtest_brief=1 &&
python3 tests/test_diff_trace.py 2>&1 | tail -n 3
} > $OUT/tests_step7.txt.tmp 2>&1
save tests_step7.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
