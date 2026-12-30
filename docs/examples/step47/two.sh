#!/usr/bin/env bash
# 第 47 章第 4 節：把自己的程式放進去跑。
cd "$(dirname "$0")/../../.." || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
echo '$ riscv64-linux-gnu-gcc -static two.c -o two && scripts/run_linux.sh ./two     （暫存器的那十幾行省略）'
riscv64-linux-gnu-gcc -static docs/examples/step47/two.c -o "$T/two" || exit 2
scripts/run_linux.sh "$T/two" | grep -vE '^ .* : [0-9a-f]{16}|^epc|^CPU|^Hardware|^Code|^$'
echo "結束碼 ${PIPESTATUS[0]}"
