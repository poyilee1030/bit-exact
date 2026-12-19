#!/usr/bin/env bash
# 重錄第一章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step01/record.sh
# 每一段指令和章裡的「貼上執行」塊逐字相同。輸出依機器而異（版本號），重錄後要重看章的解讀。
set -uo pipefail
OUT=docs/_src/runs/step01

scripts/check_host_env.sh > $OUT/check_host_env.txt 2>&1
env PATH=/usr/bin:/bin scripts/check_host_env.sh > $OUT/check_no_spike.txt 2>&1

{
mkdir -p /tmp/step01
riscv64-unknown-elf-gcc -march=rv32im -mabi=ilp32 -nostdlib \
    -Wl,-N -Wl,--no-warn-rwx-segments -Ttext=0x80000000 \
    -o /tmp/step01/hello.elf docs/examples/step01/hello_tohost.S
riscv64-unknown-elf-readelf -h /tmp/step01/hello.elf | sed -n '1,3p;8,11p'
} > $OUT/readelf_rv32.txt 2>&1

{
gcc -c -x assembler /dev/null -o /tmp/step01/empty_x86.o
readelf -h /tmp/step01/empty_x86.o | sed -n '1,3p;8,9p'
} > $OUT/readelf_x86.txt 2>&1

printf '3.10.2\n3.22\n' | sort -V > $OUT/sort_v.txt 2>&1

spike --isa=rv32im --log-commits /tmp/step01/hello.elf 2>&1 | head -n 13 > $OUT/spike_log.txt

{
spike --isa=rv32im /tmp/step01/hello.elf; echo "spike 結束碼：$?"
} > $OUT/spike_rc.txt 2>&1

{
sed 's/li   t0, 1/li   t0, 7/' docs/examples/step01/hello_tohost.S > /tmp/step01/fail.S
riscv64-unknown-elf-gcc -march=rv32im -mabi=ilp32 -nostdlib \
    -Wl,-N -Wl,--no-warn-rwx-segments -Ttext=0x80000000 \
    -o /tmp/step01/fail.elf /tmp/step01/fail.S
spike --isa=rv32im /tmp/step01/fail.elf; echo "spike 結束碼：$?"
} > $OUT/spike_fail.txt 2>&1
echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
