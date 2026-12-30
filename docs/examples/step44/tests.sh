#!/usr/bin/env bash
# docs/examples/step44/tests.sh — 板子的測試。在 repo 根目錄執行（先跑過 scripts/regress.sh --group qemu）。
bash tests/test_qemu_board.sh build/regress-qemu/bitexact build/regress-qemu/fw | sed 's/換了 [0-9]* 次/換了很多次/'
