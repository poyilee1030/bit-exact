#!/usr/bin/env bash
# 第 51 章第 1 節：編 hello.cpp，在 QEMU 的 Linux 裡跑。先跑過 scripts/regress.sh --group linux。
set -o pipefail
cd "$(dirname "$0")/../../.." || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
echo '$ riscv64-linux-gnu-g++ -static -Ilinux/uapi hello.cpp -o hello'
riscv64-linux-gnu-g++ -std=c++20 -static -Ilinux/uapi docs/examples/step51/hello.cpp -o "$T/hello" || exit 1
scripts/cnn_layers.py "$T/cnn.bin" > /dev/null || exit 2
echo '$ scripts/run_linux.sh --npu … --module bitexact_npu.ko ./hello'
scripts/run_linux.sh --npu build/regress-linux/libbitexact_npu.so --module "$(scripts/build_driver.sh)" --file "/cnn.bin=$T/cnn.bin" "$T/hello" | grep -vE '^$|taints'
