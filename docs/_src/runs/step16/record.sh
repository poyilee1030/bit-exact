#!/usr/bin/env bash
# 重錄第十六章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step16/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step16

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
./build/dev/bitexact npu-run models/tiny_cnn.bin models/test_inputs.bin --npu-model=cycle --npu-buffers=256,256,256
} > $OUT/run_tiled.txt.tmp 2>&1
save run_tiled.txt 0 $?

{
python3 scripts/report_npu.py models/tiny_cnn.bin --bitexact build/dev/bitexact --images models/test_inputs.bin | tail -9
} > $OUT/report.txt.tmp 2>&1
save report.txt 0 $?

{
bash docs/examples/step16/halo.sh
} > $OUT/halo.txt.tmp 2>&1
save halo.txt 0 $?

{
bash tests/test_e2e_cycle.sh build/dev/bitexact
} > $OUT/e2e.txt.tmp 2>&1
save e2e.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='Dma*:Tiling*' --gtest_brief=1 &&
python3 tests/test_report_npu.py 2>&1 | tail -1
} > $OUT/tests_step16.txt.tmp 2>&1
save tests_step16.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
