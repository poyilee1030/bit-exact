#!/usr/bin/env bash
# docs/examples/step44/demo.sh — 同一個 ELF，先在模擬器、再在 QEMU 上跑。在 repo 根目錄執行（先跑過 scripts/regress.sh --group qemu）。
B=build/regress-qemu
for elf in crc32-O2 two_tasks; do
    echo "== $elf.elf：bitexact run =="
    $B/bitexact run $B/fw/$elf.elf --max-insns 20000000 2> /dev/null; echo "結束碼 $?"
    echo "== $elf.elf：QEMU =="
    scripts/run_qemu.sh $B/fw/$elf.elf < /dev/null; echo "結束碼 $?"
    echo
done
