#!/usr/bin/env bash
# docs/examples/step18/wrong_zp.sh — 韌體忘了沿著層傳 zero point（每一層都用模型輸入的 zero point），
# 看每層的檢查碼從哪一層開始和標準答案不同。在 /tmp/step18/mut 複製一份 npu_demo.c 再改，repo 本身不動。
# 在 repo 根目錄執行；要先建好 build/dev（bitexact 與韌體）。
set -euo pipefail
rm -rf /tmp/step18/mut
mkdir -p /tmp/step18/mut
python3 - fw/apps/npu_demo.c /tmp/step18/mut/npu_demo.c <<'PY'
import sys
s = open(sys.argv[1]).read()
old = "            zin = layer_out_zp[k];"
if old not in s:
    sys.exit("突變沒發生：fw/apps/npu_demo.c 的寫法變了，要跟著改")
open(sys.argv[2], "w").write(s.replace(old, "            zin = in_zp;  // 突變：忘了傳下去"))
PY
riscv64-unknown-elf-gcc -march=rv32im_zicsr -mabi=ilp32 -O2 -ffreestanding -nostdlib -nostartfiles \
    -fno-tree-loop-distribute-patterns -Wl,--no-warn-rwx-segments -Ifw/lib -Ifw/drivers -Iinclude \
    -Wa,-Imodels -T fw/link.ld -o /tmp/step18/mut/npu_demo_poll.elf \
    fw/crt0.S fw/lib/print.c fw/lib/rv_console.c /tmp/step18/mut/npu_demo.c fw/apps/npu_blobs.S \
    fw/drivers/npu.c fw/drivers/npu_trap.S -lgcc
python3 scripts/npu_fw_reference.py --bitexact build/dev/bitexact > /tmp/step18/mut/ref.txt
./build/dev/bitexact run /tmp/step18/mut/npu_demo_poll.elf --npu-model=functional --max-insns 30000000 2>/dev/null |
    grep -E '^(layer|correct) ' > /tmp/step18/mut/got.txt
grep -v '^pred ' /tmp/step18/mut/ref.txt > /tmp/step18/mut/want.txt
echo "== 左：標準答案　右：忘了傳 zero point 的韌體"
paste -d'|' /tmp/step18/mut/want.txt /tmp/step18/mut/got.txt | awk -F'|' '{ printf "%-36s %s %s\n", $1, ($1 == $2 ? "==" : "!="), $2 }'
