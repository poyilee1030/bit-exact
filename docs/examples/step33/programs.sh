#!/usr/bin/env bash
# docs/examples/step33/programs.sh — 三支 C 程式，關掉與打開 forwarding。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
for p in crc32 sort matmul; do
    echo "== $p-O2"
    build/dev/bitexact run "build/dev/fw/$p-O2.elf" --cpu-model=pipeline --no-forwarding 2>&1 >/dev/null | grep PIPELINE
    build/dev/bitexact run "build/dev/fw/$p-O2.elf" --cpu-model=pipeline 2>&1 >/dev/null | grep PIPELINE
done
