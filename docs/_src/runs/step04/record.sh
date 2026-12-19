#!/usr/bin/env bash
# 重錄第四章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step04/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
#
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出：
# 編譯失敗、檔案不在時不會把錯誤訊息當成「實跑輸出」存起來。
set -uo pipefail
OUT=docs/_src/runs/step04

# save <檔名> <預期的結束碼>：把暫存檔換成正式的輸出；結束碼不對就停下（回 1）。
save() {
    local name="$1" want="$2" got="$3"
    if [[ "$got" != "$want" ]]; then
        echo "錄 $name 失敗：結束碼 $got，預期 $want（輸出留在 $OUT/$name.tmp）" >&2
        exit 1
    fi
    mv "$OUT/$name.tmp" "$OUT/$name"
}

{
mkdir -p /tmp/step04
riscv64-unknown-elf-gcc -march=rv32i -mabi=ilp32 -nostdlib -Wl,-Ttext=0x80000000 \
    -o /tmp/step04/sum.elf test/asm/sum_1_to_10.S
riscv64-unknown-elf-objdump -d /tmp/step04/sum.elf | tail -n 10
} > $OUT/objdump_sum.txt.tmp 2>&1
save objdump_sum.txt 0 $?

{
riscv64-unknown-elf-objcopy -O binary /tmp/step04/sum.elf /tmp/step04/sum.bin &&
g++ -std=c++20 -Iinclude -o /tmp/step04/run_sum docs/examples/step04/run_sum.cpp \
    src/hart.cpp src/bus.cpp src/ram.cpp src/decode.cpp &&
/tmp/step04/run_sum /tmp/step04/sum.bin
} > $OUT/run_sum.txt.tmp 2>&1
save run_sum.txt 0 $?

# 這一段的最後一個指令「應該」失敗：UBSan 抓到未定義行為、結束碼 1。
{
g++ -std=c++20 -o /tmp/step04/shift docs/examples/step04/shift_demo.cpp &&
/tmp/step04/shift 33 &&
g++ -std=c++20 -fsanitize=undefined -fno-sanitize-recover=all \
    -o /tmp/step04/shift_ub docs/examples/step04/shift_demo.cpp &&
/tmp/step04/shift_ub 33
} > $OUT/shift.txt.tmp 2>&1
save shift.txt 1 $?

{
cmake -S . -B build/dev -G Ninja > /dev/null &&
cmake --build build/dev --target bitexact_tests > /dev/null &&
./build/dev/test/bitexact_tests --gtest_filter='Hart*:Ram*:SystemBus*' --gtest_brief=1
} > $OUT/gtest_step4.txt.tmp 2>&1
save gtest_step4.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
