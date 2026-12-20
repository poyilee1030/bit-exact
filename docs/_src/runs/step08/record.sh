#!/usr/bin/env bash
# 重錄第八章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step08/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step08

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
scripts/run_riscv_tests.sh --bitexact build/dev/bitexact | grep -E 'rv32um|通過'
} > $OUT/run_um.txt.tmp 2>&1
save run_um.txt 0 $?

{
scripts/diff_spike.sh --bitexact build/dev/bitexact \
    $(grep rv32um build/riscv-tests/tests.list) build/dev/test/asm/muldiv_sweep.elf
} > $OUT/diff_um.txt.tmp 2>&1
save diff_um.txt 0 $?

{
mkdir -p /tmp/step08 &&
build/dev/bitexact run build/dev/test/asm/muldiv_sweep.elf --trace /tmp/step08/sweep.log &&
sed -n '5,14p' /tmp/step08/sweep.log
} > $OUT/sweep_head.txt.tmp 2>&1
save sweep_head.txt 0 $?

{
sed -n '2021,2030p' /tmp/step08/sweep.log
} > $OUT/sweep_overflow.txt.tmp 2>&1
save sweep_overflow.txt 0 $?

{
bash docs/examples/step08/mutate_overflow.sh
} > $OUT/mutate_overflow.txt.tmp 2>&1
save mutate_overflow.txt 1 $?

{
./build/dev/test/bitexact_tests --gtest_filter='MulDiv*:DecodeVectors*:DecodeIllegal*' --gtest_brief=1
} > $OUT/tests_step8.txt.tmp 2>&1
save tests_step8.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
