#!/usr/bin/env bash
# 第 49 章第 5 節：讓 QEMU 的 NPU 在第 3 次啟動之後永遠做不完。
cd "$(dirname "$0")/../../.." || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
KO="$(scripts/build_driver.sh)" || exit 2
riscv64-linux-gnu-gcc -static -o "$T/tool" linux/tests/module_tool.c || exit 2
scripts/cnn_layers.py "$T/selftest.bin" > /dev/null
echo '$ scripts/run_linux.sh --npu … --qemu "-global bitexact-npu.x-test-hang=3" ./tool load=selftest=7,timeout_ms=500'
scripts/run_linux.sh --npu build/regress-linux/libbitexact_npu.so --file "/bitexact_npu.ko=$KO" --file "/lib/firmware/bitexact/selftest.bin=$T/selftest.bin" \
    --qemu "-global bitexact-npu.x-test-hang=3" "$T/tool" load=selftest=7,timeout_ms=500 | grep -E '^bitexact-npu|result'
