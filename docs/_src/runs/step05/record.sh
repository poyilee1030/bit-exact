#!/usr/bin/env bash
# 重錄第五章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step05/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step05

save() {
    local name="$1" want="$2" got="$3"
    if [[ "$got" != "$want" ]]; then
        echo "錄 $name 失敗：結束碼 $got，預期 $want（輸出留在 $OUT/$name.tmp）" >&2
        exit 1
    fi
    mv "$OUT/$name.tmp" "$OUT/$name"
}

{
mkdir -p /tmp/step05 &&
riscv64-unknown-elf-gcc -march=rv32i_zicsr -mabi=ilp32 -nostdlib -Wl,-Ttext=0x80000000 \
    -o /tmp/step05/trap.elf test/asm/trap_mcause.S &&
riscv64-unknown-elf-objcopy -O binary /tmp/step05/trap.elf /tmp/step05/trap.bin &&
g++ -std=c++20 -Iinclude -o /tmp/step05/run_trap docs/examples/step05/run_trap.cpp \
    src/hart.cpp src/bus.cpp src/ram.cpp src/decode.cpp src/csr.cpp src/trap.cpp src/tohost.cpp &&
/tmp/step05/run_trap /tmp/step05/trap.bin
} > $OUT/run_trap.txt.tmp 2>&1
save run_trap.txt 0 $?

{
cmake -S . -B build/dev -G Ninja > /dev/null &&
cmake --build build/dev --target bitexact_tests > /dev/null &&
./build/dev/test/bitexact_tests --gtest_filter='Csr*:Trap*:ToHost*:DecodeSystem*' --gtest_brief=1
} > $OUT/gtest_step5.txt.tmp 2>&1
save gtest_step5.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
