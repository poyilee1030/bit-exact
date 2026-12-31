#!/usr/bin/env bash
# 第 52 章第 4 節：一次呼叫的時間花在哪裡。數字隨機器而變，看的是相對的大小。
set -o pipefail
cd "$(dirname "$0")/../../.." || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
riscv64-linux-gnu-g++ -std=c++20 -O2 -static -Ilinux/uapi docs/examples/step52/latency.cpp -o "$T/latency" || exit 1
scripts/run_linux.sh --npu build/regress-linux/libbitexact_npu.so --module "$(scripts/build_driver.sh)" "$T/latency" | grep ' us$'
