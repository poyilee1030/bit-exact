#!/usr/bin/env bash
# docs/examples/step36/skip.sh [暫存器編號] — switch.S 少存一個暫存器會怎樣。在 repo 根目錄執行（要先建置過 build/dev）。
r="${1:-9}"
t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT
grep -vE "^ *sw +x$r, " fw/minirtos/switch.S > "$t/switch.S"
riscv64-unknown-elf-gcc -march=rv32im_zicsr -mabi=ilp32 -O2 -ffreestanding -nostdlib -nostartfiles -fno-tree-loop-distribute-patterns \
    -Wl,--no-warn-rwx-segments -Ifw/lib -Ifw/minirtos -T fw/link.ld -o "$t/m.elf" \
    fw/crt0.S fw/lib/print.c fw/lib/rv_console.c fw/apps/two_tasks.c fw/apps/reg_task.S fw/minirtos/sched.c "$t/switch.S" -lgcc
build/dev/bitexact run "$t/m.elf" --max-insns 20000000 2>&1 | grep -v tohost
exit 0
