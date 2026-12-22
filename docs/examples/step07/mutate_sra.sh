#!/usr/bin/env bash
# docs/examples/step07/mutate_sra.sh — 故意把 SRA（算術右移）改成邏輯右移，看 Spike 差分比對能不能指出位置。
# 在 /tmp/step07/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行。
set -euo pipefail
rm -rf /tmp/step07/mut
mkdir -p /tmp/step07/mut
cp -r CMakeLists.txt include src test fw /tmp/step07/mut/
# 只有 SRA 那一行是「as_signed(a) >> (b & 31)」；SRAI 移的是立即數，不受影響。
sed -i 's|static_cast<uint32_t>(as_signed(a) >> (b \& 31))|a >> (b \& 31)|' /tmp/step07/mut/src/hart.cpp
grep -q 'case Op::SRA: write_rd(d.rd, a >> (b & 31));' /tmp/step07/mut/src/hart.cpp
cmake -S /tmp/step07/mut -B /tmp/step07/mut/build -G Ninja -DBITEXACT_RTL=OFF > /dev/null
cmake --build /tmp/step07/mut/build --target bitexact > /dev/null
scripts/diff_spike.sh --bitexact /tmp/step07/mut/build/bitexact build/riscv-tests/rv32ui-p-sra
