#!/usr/bin/env bash
# docs/examples/step45/tests.sh — C 介面與外殼的測試。在 repo 根目錄執行（先跑過 scripts/regress.sh --group all）。
build/regress-gcc/test/bitexact_tests --gtest_filter='NpuCApi.*' 2>&1 | grep -E '^\[ +(OK|FAILED) +\] N' | sed 's/ ([0-9]* ms)//'
python3 tests/test_qemu_npu_regs.py --lib build/regress-qemu/libbitexact_npu.so -v 2>&1 |
    grep -E '\.\.\. |^Ran|^OK|^FAILED' | sed -E 's/^(test_[a-z_0-9]+) .*\.\.\. (.*)$/\2  \1/; s/^2 萬次.*\.\.\. (.*)$/\1  test_random_traffic_matches_the_model（2 萬次）/; s/ in [0-9.]+s$//'
