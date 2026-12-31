#!/usr/bin/env bash
# 第 52 章第 1 節：編 bxnpu_run，在 QEMU 的 Linux 裡跑 300 張。MODEL=檔案 可以換成別的模型。先跑過 scripts/regress.sh --group linux。
set -o pipefail
cd "$(dirname "$0")/../../.." || exit 2
MODEL="${MODEL:-models/tiny_cnn.bin}"
APP="$(scripts/build_linux_apps.sh)" || exit 1
echo '$ scripts/run_linux.sh --npu … --module bitexact_npu.ko … bxnpu_run --check model.bin images.bin'
scripts/run_linux.sh --npu build/regress-linux/libbitexact_npu.so --module "$(scripts/build_driver.sh)" \
    --file "/model.bin=$MODEL" --file /images.bin=models/test_inputs.bin "$APP" --check /model.bin /images.bin | grep -vE '^$|taints' | cut -c1-80 || exit 1
echo '$ scripts/npu_fw_reference.py --numpy --count 300        （NumPy 自己算的）'
scripts/npu_fw_reference.py --numpy --count 300 --model "$MODEL" | cut -c1-80
