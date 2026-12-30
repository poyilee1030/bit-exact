#!/usr/bin/env bash
# 第 46 章第 5 節：1000 個隨機層。先跑過 scripts/regress.sh --group qemu。
set -euo pipefail
cd "$(dirname "$0")/../../.."
B=build/regress-qemu; T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
$B/test/dump_random_layers "$T/in" 1000
python3 scripts/random_layers.py "$T/in" "$T/layers"
python3 tests/test_qemu_npu_random.py --layers "$T/layers" --lib $B/libbitexact_npu.so -v 2>&1 | awk '/^test_/ {name=$1} / \.\.\. / {print $NF "  " name} /^(Ran|OK|FAILED)/ {sub(/ in .*/, ""); print}'
