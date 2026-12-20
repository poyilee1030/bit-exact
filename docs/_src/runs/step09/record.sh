#!/usr/bin/env bash
# 重錄第九章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step09/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step09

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
scripts/run_fw_apps.sh --bitexact build/dev/bitexact --fw-dir build/dev/fw
} > $OUT/run_fw.txt.tmp 2>&1
save run_fw.txt 0 $?

{
build/dev/fw/host_crc32 &&
build/dev/bitexact run build/dev/fw/crc32-O2.elf
} > $OUT/crc32_both.txt.tmp 2>&1
save crc32_both.txt 0 $?

{
riscv64-unknown-elf-nm -n build/dev/fw/crc32-O2.elf |
    grep -E ' (_start|main|table|tohost|__global_pointer\$|__bss_start|__bss_end|_end|__stack_top)$'
} > $OUT/nm_crc32.txt.tmp 2>&1
save nm_crc32.txt 0 $?

{
riscv64-unknown-elf-objdump -d build/dev/fw/crc32-O2.elf | sed -n '/<_start>:/,/^$/p'
} > $OUT/start_crc32.txt.tmp 2>&1
save start_crc32.txt 0 $?

{
build/dev/bitexact run build/dev/test/asm/console_regs.elf &&
scripts/diff_spike.sh --bitexact build/dev/bitexact build/dev/test/asm/console_regs.elf
} > $OUT/console_regs.txt.tmp 2>&1
save console_regs.txt 0 $?

{
for f in build/dev/fw/*.elf; do
    riscv64-unknown-elf-objdump -d -M no-aliases "$f" | awk '/^ *[0-9a-f]+:\t/ {print $3}'
done | sort | uniq -c | sort -rn | awk '{printf "%s %s\n", $1, $2}'
} > $OUT/insn_mix.txt.tmp 2>&1
save insn_mix.txt 0 $?

{
riscv64-unknown-elf-objdump -d build/dev/fw/matmul-O2.elf | grep -E 'jal.*<mem(set|cpy)>' &&
riscv64-unknown-elf-objdump -d build/dev/fw/sort-O0.elf | grep -E 'jal.*<mem(set|cpy)>'
} > $OUT/memcalls.txt.tmp 2>&1
save memcalls.txt 0 $?

{
scripts/diff_spike.sh --bitexact build/dev/bitexact --max-insns 1000000 build/dev/fw/*.elf
} > $OUT/diff_fw.txt.tmp 2>&1
save diff_fw.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='Console*' --gtest_brief=1 &&
tests/test_fw_apps.sh build/dev/bitexact build/dev/fw
} > $OUT/tests_step9.txt.tmp 2>&1
save tests_step9.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
