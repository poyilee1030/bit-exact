#!/usr/bin/env bash
# docs/examples/step43/tests.sh — 裝置的測試，一項一行。在 repo 根目錄執行（要先跑過 scripts/build_qemu.sh）。
(cd tests && python3 -m unittest -v test_qemu_devices 2>&1) | sed -E 's/^(test_[a-z_0-9]+) .*\.\.\. (.*)$/\2  \1/; s/ in [0-9.]+s$//' | grep -v '^-*$'
