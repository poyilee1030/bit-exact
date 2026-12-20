#!/usr/bin/env bash
# 重錄第十五章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step15/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step15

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
./build/dev/bitexact npu-run models/tiny_cnn.bin models/test_inputs.bin --npu-model=cycle
} > $OUT/run_cycle.txt.tmp 2>&1
save run_cycle.txt 0 $?

{
bash tests/test_cycle_vs_functional.sh build/dev/test/bitexact_tests build/dev/bitexact
} > $OUT/vs_functional.txt.tmp 2>&1
save vs_functional.txt 0 $?

{
bash docs/examples/step15/skew.sh
} > $OUT/skew.txt.tmp 2>&1
save skew.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='MacArray*:CycleLayers*:CycleModel*:CycleVectors*' --gtest_brief=1 &&
bash tests/test_npu_run.sh build/dev/bitexact | tail -1
} > $OUT/tests_step15.txt.tmp 2>&1
save tests_step15.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
