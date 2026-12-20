#!/usr/bin/env bash
# 重錄第六章引用的實跑輸出。在 repo 根目錄執行：bash docs/_src/runs/step06/record.sh
# 每一段 { … } 裡的指令和章裡的「貼上執行」塊逐字相同。
# 每一段先寫到暫存檔，結束碼和預期的一樣才換掉入庫的輸出。
set -uo pipefail
OUT=docs/_src/runs/step06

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
scripts/run_riscv_tests.sh --bitexact build/dev/bitexact
} > $OUT/run_all.txt.tmp 2>&1
save run_all.txt 0 $?

{
riscv64-unknown-elf-readelf -h -l build/riscv-tests/rv32ui-p-add |
    grep -E 'Class|Machine|Type:|Entry|LOAD|ATTRIB|Segment Sections|^ +0[0-9] '
} > $OUT/readelf_add.txt.tmp 2>&1
save readelf_add.txt 0 $?

{
riscv64-unknown-elf-nm build/riscv-tests/rv32ui-p-add | grep -E ' (_start|tohost|fromhost)$'
} > $OUT/nm_add.txt.tmp 2>&1
save nm_add.txt 0 $?

{
mkdir -p /tmp/step06 &&
riscv64-unknown-elf-gcc -march=rv32i_zicsr -mabi=ilp32 -static -mcmodel=medany -nostdlib \
    -nostartfiles -Ithird_party/riscv-tests/env/p -Ithird_party/riscv-tests/isa/macros/scalar \
    -Tthird_party/riscv-tests/env/p/link.ld docs/examples/step06/fail_at_3.S -o /tmp/step06/fail_at_3 &&
build/dev/bitexact run /tmp/step06/fail_at_3
} > $OUT/fail_at_3.txt.tmp 2>&1
save fail_at_3.txt 1 $?

{
spike --isa=rv32i_zicsr --priv=m build/riscv-tests/rv32ui-p-ma_data
echo "結束碼 $?"
spike --isa=rv32i_zicsr_zicclsm --priv=m build/riscv-tests/rv32ui-p-ma_data
echo "結束碼 $?"
} > $OUT/spike_ma_data.txt.tmp 2>&1
save spike_ma_data.txt 0 $?

{
./build/dev/test/bitexact_tests --gtest_filter='Elf*:System*:CsrFile.User*:CsrFile.Pmp*:CsrFile.Trigger*' \
    --gtest_brief=1
} > $OUT/gtest_step6.txt.tmp 2>&1
save gtest_step6.txt 0 $?

echo "錄好了：$(ls $OUT/*.txt | wc -l) 個檔案"
