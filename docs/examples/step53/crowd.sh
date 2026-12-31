#!/usr/bin/env bash
# 第 53 章：四顆 CPU 上，8 支程式同時用、殺掉 600 支。跑兩次：第二次的驅動被拿掉一行，被殺掉時沒有先讓 NPU 停下來。
# 先跑過 scripts/regress.sh --group linux。
set -o pipefail
cd "$(dirname "$0")/../../.." || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
riscv64-linux-gnu-g++ -std=c++20 -static -O1 -Iinclude -Ilinux/uapi linux/tests/stress.cpp -o "$T/stress" || exit 2
scripts/cnn_layers.py "$T/cnn.bin" 100 > /dev/null || exit 2
# 長的一層：0.4 毫秒，殺到一半的機會才夠大
python3 -c 'import struct, sys
sys.path[:0] = ["scripts", "scripts/golden"]
from random_layers import Layer, save
s = bytes([5]) * 1024
save(sys.argv[1], [Layer(0, 32, 32, 1, 0, 32, 32, 1, 37177, 0, struct.pack("<II7i", 3, 28, 6, 6, 1, 1, 1, -128, 127), s, s)])' "$T/long.bin" || exit 2
try() {
    scripts/run_linux.sh --timeout 200 --qemu "-smp 4" --npu build/regress-linux/libbitexact_npu.so --module "$(scripts/build_driver.sh --src "$1" "$T/out-$2")" \
        --file "/cnn.bin=$T/cnn.bin" --file "/long.bin=$T/long.bin" "$T/stress" /cnn.bin /long.bin 1 "${@:3}" 2> /dev/null | grep -E '^(share|waits|kill|PASS|FAIL)'
}
echo '# 現在的驅動'
try linux/driver 1 share=8 kill=300 || exit 1
cp -r linux/driver "$T/bad"
python3 -c 'import sys
f = sys.argv[1]; s = open(f).read(); a = "\t\tbitexact_npu_reset(npu);\n\t\t/* 別的 CPU"
assert s.count(a) == 1; open(f, "w").write(s.replace(a, "\t\t/* 別的 CPU"))' "$T/bad/npu_hw.c" || exit 2
echo '# 拿掉一行：被殺掉時沒有先讓 NPU 停下來'
try "$T/bad" 2 kill=300 || true
