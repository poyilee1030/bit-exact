#!/usr/bin/env python3
"""docs/examples/step34/worst.py — 一支程式裡，BHT 最常猜錯的幾條分支，和它們在 C 程式的哪一行。

用法：python3 docs/examples/step34/worst.py <ELF> <逐指令紀錄>。只看方向，不管時間（一條做完才猜下一條）。
"""
import subprocess
import sys
from collections import Counter

sys.path.insert(0, "scripts/golden")
import pipeline  # noqa: E402

elf, trace = sys.argv[1:]
p, seen, wrong = pipeline.Predictor("bht"), Counter(), Counter()
steps = list(pipeline.slots(open(trace, encoding="utf-8")))
for (pc, insn, trap), (after, *_) in zip(steps, steps[1:]):
    if trap or insn & 0x7F != 0x63:
        continue
    seen[pc] += 1
    wrong[pc] += p.guess(pc, insn)[1] != after
    p.update(pc, insn, after)
total = sum(wrong.values())
print(f"分支 {sum(seen.values())} 次，猜錯 {total} 次。最多的 4 條：")
for pc, n in wrong.most_common(4):
    where = subprocess.run(["riscv64-unknown-elf-addr2line", "-e", elf, hex(pc)], capture_output=True, text=True).stdout.split()[0]
    path, line = where.rsplit(":", 1)
    text = open(path, encoding="utf-8").read().splitlines()[int(line) - 1].strip()
    print(f"  {pc:08x}  {seen[pc]:5} 次錯 {n:4}（{100 * n / seen[pc]:3.0f}%）  {path.rsplit('/', 1)[1]}:{line}  {text}")
