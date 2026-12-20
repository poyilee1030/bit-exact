#!/usr/bin/env bash
# 重錄第十八章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step18/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。要有 Spike（export PATH=$HOME/.local/spike/bin:$PATH）。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step18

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
./build/dev/bitexact run build/dev/fw/npu_demo_irq.elf --max-insns 30000000
} > $OUT/run_demo.txt.tmp 2>&1
save run_demo.txt 0 $?

{
mkdir -p build/step18 &&
./build/dev/bitexact run build/dev/test/asm/npu_irq.elf --trace build/step18/npu_irq.log &&
grep -n -A8 'x14 0x0000003a' build/step18/npu_irq.log
} > $OUT/irq_trace.txt.tmp 2>&1
save irq_trace.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='InterruptTest.*:DecodeSystem.Wfi*:NpuDevice.Irq*:NpuDevice.ErrorAlso*:System.NpuInterrupt*' --gtest_brief=1
} > $OUT/tests_step18.txt.tmp 2>&1
save tests_step18.txt 0 $?

{
bash tests/test_npu_fw.sh build/dev/bitexact build/dev/fw
} > $OUT/npu_fw.txt.tmp 2>&1
save npu_fw.txt 0 $?

{
bash docs/examples/step18/wrong_zp.sh
} > $OUT/wrong_zp.txt.tmp 2>&1
save wrong_zp.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
