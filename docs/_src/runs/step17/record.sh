#!/usr/bin/env bash
# 重錄第十七章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step17/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step17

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
mkdir -p build/step17 &&
./build/dev/bitexact run build/dev/test/asm/npu_relu.elf --trace build/step17/npu_relu.log &&
grep -n -E '0x1001001[04c]' build/step17/npu_relu.log
} > $OUT/run_npu.txt.tmp 2>&1
save run_npu.txt 0 $?

{
bash docs/examples/step17/late_done.sh
} > $OUT/late_done.txt.tmp 2>&1
save late_done.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='NpuDevice*:System.Npu*' --gtest_brief=1
} > $OUT/tests_step17.txt.tmp 2>&1
save tests_step17.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
