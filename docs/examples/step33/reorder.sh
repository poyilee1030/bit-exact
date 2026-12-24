#!/usr/bin/env bash
# docs/examples/step33/reorder.sh — 把 add 往後搬兩行，離 lw 遠一點：結果一樣，load-use 的停頓不見了。
# 在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
D=/tmp/step33; mkdir -p "$D"
python3 - docs/examples/step32/small.S "$D/moved.S" <<'PY'
import sys
lines = open(sys.argv[1], encoding="utf-8").read().splitlines(keepends=True)
i = next(k for k, l in enumerate(lines) if l.split()[:2] == ["add", "a0,"])
lines[i:i + 3] = lines[i + 1:i + 3] + [lines[i]]
open(sys.argv[2], "w", encoding="utf-8").writelines(lines)
PY
diff docs/examples/step32/small.S "$D/moved.S" | grep '^[<>]' || true
for s in docs/examples/step32/small.S "$D/moved.S"; do
    riscv64-unknown-elf-gcc -march=rv32im_zicsr_zifencei -mabi=ilp32 -nostdlib -nostartfiles \
        -T test/asm/elf_sample.ld "$s" -o "$D/a.elf"
    echo "== $(basename "$s")"
    build/dev/bitexact run "$D/a.elf" --cpu-model=pipeline 2>&1 | grep PIPELINE
done
