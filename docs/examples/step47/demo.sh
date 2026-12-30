#!/usr/bin/env bash
# 第 47 章第 1 節：開機，看每一層說了什麼。先跑過 scripts/regress.sh --group linux。
cd "$(dirname "$0")/../../.." || exit 2
echo '$ scripts/run_linux.sh --verbose        （一百多行裡挑出來的）'
scripts/run_linux.sh --verbose | grep -E '^OpenSBI v|^Boot HART MEDELEG|^Linux version|^Machine model|^riscv-plic|ttyS0 at|^Memory:|^Run |^init:|Power down' | cut -c 1-100
