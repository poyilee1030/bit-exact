#!/usr/bin/env bash
# 第 49 章第 1 節：驅動自己跑 1000 層，再看中斷的次數。先跑過 scripts/regress.sh --group linux。
cd "$(dirname "$0")/../../.." || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
KO="$(scripts/build_driver.sh)" || exit 2
riscv64-linux-gnu-gcc -static -o "$T/tool" linux/tests/module_tool.c || exit 2
echo '$ scripts/cnn_layers.py selftest.bin        （小 CNN 的七層，答案由 NumPy 算）'
scripts/cnn_layers.py "$T/selftest.bin"
echo '$ scripts/run_linux.sh --npu … ./tool load=selftest=1000 cat=/proc/interrupts'
scripts/run_linux.sh --npu build/regress-linux/libbitexact_npu.so --file "/bitexact_npu.ko=$KO" --file "/lib/firmware/bitexact/selftest.bin=$T/selftest.bin" \
    "$T/tool" load=selftest=1000 cat=/proc/interrupts | grep -vE '^$|taints'
