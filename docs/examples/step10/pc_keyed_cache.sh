#!/usr/bin/env bash
# docs/examples/step10/pc_keyed_cache.sh — 把解碼快取的鍵從「指令字」改成「PC」，看自己改寫自己的程式出什麼事。
# 在 /tmp/step10/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行（需要先建好 build/dev）。
set -euo pipefail
rm -rf /tmp/step10/mut
mkdir -p /tmp/step10/mut
cp -r CMakeLists.txt include src test fw /tmp/step10/mut/
# 命中的條件和存進去的鍵都換成 pc_（「同一個位址就是同一條指令」的直覺）。
sed -i -e 's/if (e.valid \&\& e.key == insn) {/if (e.valid \&\& e.key == pc_) {/' \
       -e 's/e = {insn, true, decode(insn)};/e = {pc_, true, decode(insn)};/' /tmp/step10/mut/src/hart.cpp
# 確認兩處都改到了（寫成 if：set -e 不管以 ! 開頭的命令）。
if ! grep -q 'e.valid && e.key == pc_' /tmp/step10/mut/src/hart.cpp ||
   ! grep -q 'e = {pc_, true, decode(insn)};' /tmp/step10/mut/src/hart.cpp; then
    echo "突變沒發生：src/hart.cpp 的寫法變了，sed 的樣式要跟著改" >&2
    exit 2
fi
cmake -S /tmp/step10/mut -B /tmp/step10/mut/build -G Ninja -DBITEXACT_RTL=OFF > /dev/null
cmake --build /tmp/step10/mut/build --target bitexact > /dev/null
# 用突變後的模擬器跑 selfmod.S，和 Spike 逐指令比：第一個不同的地方就是快取給了舊的解碼結果。
scripts/diff_spike.sh --bitexact /tmp/step10/mut/build/bitexact build/dev/test/asm/selfmod.elf || true
