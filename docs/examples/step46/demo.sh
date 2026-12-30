#!/usr/bin/env bash
# 第 46 章第 1 節：同一支韌體在 QEMU 裡用 NPU 跑完 100 張，和 NumPy 的答案比。先跑過 scripts/regress.sh --group qemu。
set -euo pipefail
cd "$(dirname "$0")/../../.."
B=build/regress-qemu
echo '$ scripts/run_qemu.sh npu_demo_irq.elf | tee qemu.txt'
scripts/run_qemu.sh $B/fw/npu_demo_irq.elf | tee /tmp/step46-qemu.txt | cut -c 1-72 | grep -v core_instret
echo '$ diff <(scripts/npu_fw_reference.py --numpy) <(grep -E "^(layer|pred|correct)" qemu.txt) && echo 和 NumPy 相同'
diff <(python3 scripts/npu_fw_reference.py --numpy) <(grep -E '^(layer|pred|correct)' /tmp/step46-qemu.txt) && echo 和 NumPy 相同
rm -f /tmp/step46-qemu.txt
