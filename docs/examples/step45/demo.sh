#!/usr/bin/env bash
# docs/examples/step45/demo.sh — NPU 出現在 QEMU 的板子上。在 repo 根目錄執行（先跑過 scripts/regress.sh --group qemu）。
B=build/regress-qemu
QEMU="${BITEXACT_QEMU:-$HOME/.local/qemu}/bin/qemu-system-riscv32"

echo "== 函式庫露出的名字 =="
nm -D --defined-only $B/libbitexact_npu.so | cut -d' ' -f2-

# 一行一個 qtest 命令；最後寫 tohost 讓 QEMU 結束（第 43 章）。
regs() {
    printf '%s\n' "readl 0x10010000" "readl 0x10010008" "writel 0x10010024 0x80004000" "readl 0x10010024" "writel 0x80001000 1" |
        timeout 10 "$QEMU" -M "bitexact,tohost=0x80001000$1" -nodefaults -display none -accel qtest -qtest stdio -qtest-log none 2> /dev/null |
        paste -d ' ' <(printf '%s\n' "ID     " "CONFIG " "寫 IN_ADDR" "讀 IN_ADDR") - | head -4
}
echo; echo "== 沒有給函式庫 =="; regs ""
echo; echo "== 給了函式庫 ==";   regs ",npu-lib=$B/libbitexact_npu.so"

echo; echo "== 用指令讀寫錯的寬度（npu_access_width.S）=="
$B/bitexact run $B/test/asm/npu_access_width.elf 2>&1 | sed "s,$B/test/asm/,,"
scripts/run_qemu.sh $B/test/asm/npu_access_width.elf < /dev/null; echo "QEMU 的結束碼 $?"
