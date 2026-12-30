#!/usr/bin/env bash
# docs/examples/step43/demo.sh — 從外面讀寫板子上的位址，一條 RISC-V 指令都不跑。在 repo 根目錄執行（要先跑過 scripts/build_qemu.sh）。
QEMU="${BITEXACT_QEMU:-$HOME/.local/qemu}/bin/qemu-system-riscv32"
BOARD=(-M "bitexact,tohost=0x80001000" -nodefaults -display none)

# talk <命令>…：一行一個 qtest 命令送進去，左邊印命令、右邊印 QEMU 的回答；最後印它說的話與結束碼。
talk() {
    local out rc=0 err
    err="$(mktemp)"
    out="$(printf '%s\n' "$@" | timeout 10 "$QEMU" "${BOARD[@]}" -accel qtest -qtest stdio -qtest-log none 2>"$err")" || rc=$?
    paste -d '|' <(printf '%s\n' "$@") <(echo "$out") | awk -F'|' '{ printf "%-32s %s\n", $1, $2 }'
    sed 's/^qemu-system-riscv32: //' "$err"
    rm -f "$err"
    echo "結束碼 $rc"
}

echo "== RAM 與 tohost =="
talk "writel 0x80000ffc 0x11111111" "readl 0x80000ffc" "writel 0x80001000 0x0" "writel 0x80001000 0xb"
echo
echo "== 寫 1 =="
talk "writel 0x80001000 0x1"
echo
echo "== 板子上的位址 =="
printf 'info mtree -f\nquit\n' | timeout 10 "$QEMU" "${BOARD[@]}" -accel qtest -monitor stdio | tr -d '\r' |
    grep -m 3 -E 'bitexact' | sed 's/^ *//'
