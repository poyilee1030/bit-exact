#!/usr/bin/env bash
# 第 48 章第 6 節：複製一份驅動，在 probe 裡多寫一個位元組，分別在平常的與會抓錯的核心上載入。
cd "$(dirname "$0")/../../.." || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
riscv64-linux-gnu-gcc -static -o "$T/tool" linux/tests/module_tool.c || exit 2
cp -r linux/driver "$T/driver"
sed -i '/^\tnpu->dev = dev;$/a\	{ u8 *p = kmalloc(13, GFP_KERNEL); p[13] = 1; kfree(p); }' "$T/driver/bitexact_npu.c"
echo "插進第 $(grep -n 'p\[13\]' "$T/driver/bitexact_npu.c" | cut -d: -f1) 行：{ u8 *p = kmalloc(13, GFP_KERNEL); p[13] = 1; kfree(p); }"
for debug in "" --debug; do
    KO="$(scripts/build_driver.sh $debug --src "$T/driver" "$T/out$debug")" || exit 2
    echo; echo "\$ scripts/run_linux.sh $debug … ./tool load"
    scripts/run_linux.sh $debug --npu build/regress-linux/libbitexact_npu.so --file "/bitexact_npu.ko=$KO" "$T/tool" load 2>&1 |
        grep -E '^bitexact-npu|^BUG|^Write of|allocated 13|^init: result|^run_linux|^    bitexact_npu_probe' | sed "s|$T/driver/||" | cut -c 1-110
    echo "結束碼 ${PIPESTATUS[0]}"
done
