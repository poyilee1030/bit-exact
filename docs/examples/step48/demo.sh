#!/usr/bin/env bash
# 第 48 章第 1 節：載入驅動，看核心把它配給 NPU。先跑過 scripts/regress.sh --group linux。
cd "$(dirname "$0")/../../.." || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
KO="$(scripts/build_driver.sh)" || exit 2
riscv64-linux-gnu-gcc -static -o "$T/tool" linux/tests/module_tool.c || exit 2
echo '$ scripts/run_linux.sh --npu libbitexact_npu.so --file /bitexact_npu.ko=bitexact_npu.ko ./tool \'
echo '      unbound load bound cat=/proc/iomem unload cat=/proc/iomem      （RAM 的那十幾行省略）'
scripts/run_linux.sh --npu build/regress-linux/libbitexact_npu.so --file "/bitexact_npu.ko=$KO" "$T/tool" \
    unbound load bound cat=/proc/iomem unload cat=/proc/iomem | grep -vE '^ |^8|taints|^$'
