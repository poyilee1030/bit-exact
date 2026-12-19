#!/usr/bin/env bash
# 重錄第四章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step04/record.sh
# 每一段指令和章裡的「貼上執行」塊逐字相同。
set -uo pipefail
OUT=docs/_src/runs/step04
mkdir -p /tmp/step04

{
riscv64-unknown-elf-gcc -march=rv32i -mabi=ilp32 -nostdlib -Wl,-Ttext=0x80000000 \
    -o /tmp/step04/sum.elf test/asm/sum_1_to_10.S
riscv64-unknown-elf-objdump -d /tmp/step04/sum.elf | tail -n 10
} > $OUT/objdump_sum.txt 2>&1

{
riscv64-unknown-elf-objcopy -O binary /tmp/step04/sum.elf /tmp/step04/sum.bin
g++ -std=c++20 -Iinclude -o /tmp/step04/run_sum docs/examples/step04/run_sum.cpp \
    src/hart.cpp src/bus.cpp src/ram.cpp src/decode.cpp
/tmp/step04/run_sum /tmp/step04/sum.bin
} > $OUT/run_sum.txt 2>&1

{
g++ -std=c++20 -o /tmp/step04/shift docs/examples/step04/shift_demo.cpp
/tmp/step04/shift 33
g++ -std=c++20 -fsanitize=undefined -fno-sanitize-recover=all \
    -o /tmp/step04/shift_ub docs/examples/step04/shift_demo.cpp
/tmp/step04/shift_ub 33
} > $OUT/shift.txt 2>&1

{
cmake -S . -B build/dev -G Ninja > /dev/null
cmake --build build/dev --target bitexact_tests > /dev/null
./build/dev/test/bitexact_tests --gtest_filter='Hart*:Ram*:SystemBus*' --gtest_brief=1
} > $OUT/gtest_step4.txt 2>&1

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
