#!/usr/bin/env bash
# docs/examples/step08/mutate_overflow.sh — 拿掉 DIV 的「有號溢位」特殊情形，看 C++ 的未定義行為長什麼樣子。
# 在 /tmp/step08/mut 複製一份原始碼再改，repo 本身不動。在 repo 根目錄執行（需要先建好 build/dev）。
set -euo pipefail
rm -rf /tmp/step08/mut
mkdir -p /tmp/step08/mut
cp -r CMakeLists.txt include src test fw /tmp/step08/mut/
# DIV 的特殊情形（兩行）：-2^31 / -1 直接得 -2^31。拿掉之後就會真的去算 INT32_MIN / -1。
# REM 的同一個條件後面接的是 write_rd(d.rd, 0)，不受影響。
sed -i '/else if (a == kInt32Min \&\& b == 0xFFFFFFFFu)/{N;/kInt32Min);/d}' /tmp/step08/mut/src/hart.cpp
# 確認真的刪掉了（寫成 if：set -e 不管以 ! 開頭的命令，「! grep」失敗也不會停）。
if grep -q 'write_rd(d.rd, kInt32Min);' /tmp/step08/mut/src/hart.cpp; then
    echo "突變沒發生：src/hart.cpp 的寫法變了，sed 的樣式要跟著改" >&2
    exit 2
fi
cmake -S /tmp/step08/mut -B /tmp/step08/mut/build -G Ninja -DBITEXACT_RTL=OFF > /dev/null
cmake --build /tmp/step08/mut/build --target bitexact > /dev/null
# Debug 建置開了 UBSan（-fno-sanitize-recover）：遇到未定義行為就印出位置並結束。
/tmp/step08/mut/build/bitexact run build/dev/test/asm/muldiv_sweep.elf 2>&1 |
    sed -e 's|/tmp/step08/mut/||' -e 's/==[0-9]*==/==PID==/' | head -n 3
