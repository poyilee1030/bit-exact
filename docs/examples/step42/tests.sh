#!/usr/bin/env bash
# docs/examples/step42/tests.sh — 手算的兩條時間軸、飢餓。在 repo 根目錄執行（先建置過 build/dev）。
for t in FixedPriorityMatchesTheHandDrawnTimeline RoundRobinMatchesTheHandDrawnTimeline FixedPriorityStarvesTheOther RoundRobinNeverStarves; do
    build/dev/test/tlm/bitexact_tlm_tests --gtest_filter="Arbiter.$t" 2>&1 | grep -E '^\[ +(OK|FAILED) +\] Arb' | sed 's/ ([0-9]* ms)//'
done
