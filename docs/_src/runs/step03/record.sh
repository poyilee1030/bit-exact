#!/usr/bin/env bash
# 重錄第三章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step03/record.sh
# 每一段指令和章裡的「貼上執行」塊逐字相同。
set -uo pipefail
OUT=docs/_src/runs/step03
mkdir -p /tmp/step03

{
printf 'addi a1, a1, 10\nsw t0, -4(sp)\nbeq a0, a1, .+16\nlui a0, 0x80000\n' > /tmp/step03/four.S
riscv64-unknown-elf-as -march=rv32i -o /tmp/step03/four.o /tmp/step03/four.S
riscv64-unknown-elf-objdump -d -M numeric,no-aliases /tmp/step03/four.o | tail -n 4
} > $OUT/objdump_four.txt 2>&1

{
g++ -std=c++20 -Iinclude -o /tmp/step03/decode_demo \
    docs/examples/step03/decode_demo.cpp src/decode.cpp
/tmp/step03/decode_demo 0x00a58593 0xfe512e23 0x00b50863 0x80000537
} > $OUT/decode_demo.txt 2>&1

{
/tmp/step03/decode_demo 0x00000000 0x02000033 0x00003003 0x30200073
} > $OUT/decode_illegal.txt 2>&1

{
scripts/gen_decode_vectors.py /tmp/step03/decode.txt
head -n 6 /tmp/step03/decode.txt
cmp /tmp/step03/decode.txt test/vectors/decode.txt && echo "和入庫的一樣"
} > $OUT/gen_vectors.txt 2>&1

{
cmake -S . -B build/dev -G Ninja > /dev/null
cmake --build build/dev --target bitexact_tests > /dev/null
./build/dev/test/bitexact_tests --gtest_filter='Decode*' --gtest_brief=1
} > $OUT/gtest_decode.txt 2>&1

{
g++ -std=c++20 -o /tmp/step03/lambda_demo docs/examples/step03/lambda_demo.cpp
/tmp/step03/lambda_demo
} > $OUT/lambda.txt 2>&1

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
