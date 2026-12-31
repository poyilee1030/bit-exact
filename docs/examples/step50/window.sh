#!/usr/bin/env bash
# 第 50 章第 1、3 節：同一個試驗跑兩次。第一次的驅動被故意拿掉一行：沒有設視窗的尾端。先跑過 scripts/regress.sh --group linux。
set -o pipefail
cd "$(dirname "$0")/../../.." || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
riscv64-linux-gnu-gcc -static -o "$T/tool" linux/tests/module_tool.c || exit 2
scripts/cnn_layers.py "$T/selftest.bin" > /dev/null || exit 2
try() {
    KO="$(scripts/build_driver.sh --src "$1" "$T/out-$2")" || exit 2
    scripts/run_linux.sh --npu build/regress-linux/libbitexact_npu.so --file "/bitexact_npu.ko=$KO" --file "/lib/firmware/bitexact/selftest.bin=$T/selftest.bin" \
        "$T/tool" load=selftest=7 | grep selftest: | sed 's/^bitexact-npu 10010000.npu: //'
}
cp -r linux/driver "$T/without"
sed -i '/NPU_DMA_LIMIT_OFFSET/d' "$T/without/npu_hw.c"
echo '# 驅動沒有設 DMA_LIMIT：等於沒有視窗'
try "$T/without" 1 || exit 1
echo '# 現在的驅動'
try linux/driver 2
