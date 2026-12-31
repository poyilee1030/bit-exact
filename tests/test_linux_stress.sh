#!/usr/bin/env bash
# tests/test_linux_stress.sh — Step 53：很多程式同時用 NPU，中途被殺掉、NPU 卡住，驅動都站得住。
# 檢查寫在 linux/tests/stress.cpp，在客體裡跑；一顆 CPU、四顆 CPU 各跑一次，四顆的再用會抓錯的核心跑一次。
#
# 用法：tests/test_linux_stress.sh <libbitexact_npu.so> <dump_random_layers> [--seed 種子] [--rounds 次數]
#   --seed    什麼時候殺、送哪一批隨機層都由它決定（預設 1）。每晚的回歸用日期（.github/workflows/ci.yml）
#   --rounds  四顆 CPU 時殺幾輪，一輪殺兩支（預設 500）；其他情況是它的五分之一
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail
usage() { echo "用法：tests/test_linux_stress.sh <libbitexact_npu.so> <dump_random_layers> [--seed 種子] [--rounds 次數]" >&2; exit 2; }
[[ $# -ge 2 && -f "$1" && -x "$2" ]] || usage
LIB="$1" DUMP="$2" SEED=1 ROUNDS=500; shift 2
while [[ $# -gt 0 ]]; do
    [[ $# -ge 2 && "$2" =~ ^[1-9][0-9]{0,8}$ ]] || usage
    case "$1" in --seed) SEED="$2" ;; --rounds) ROUNDS="$2" ;; *) usage ;; esac
    shift 2
done
FEWER=$((ROUNDS / 5 + 1))
NEED_DEBUG=1 OUTER_LIMIT=330
source "$(dirname "${BASH_SOURCE[0]}")/linux_lib.sh"
command -v riscv64-linux-gnu-g++ > /dev/null || cannot "沒有 riscv64-linux-gnu-g++（apt 的 g++-riscv64-linux-gnu）"

guest tool "$ROOT/linux/tests/module_tool.c"
guest++ stress "$ROOT/linux/tests/stress.cpp"
python3 "$ROOT/scripts/cnn_layers.py" "$WORK/cnn.bin" 100 > /dev/null || cannot "scripts/cnn_layers.py 失敗（要 NumPy：apt 的 python3-numpy）"
# 1000 個隨機層：形狀、參數什麼都有，包括會溢位的。答案由 NumPy 算。
"$DUMP" "$WORK/random.in" 1000 $(((SEED - 1) % 2000000 * 1000 + 1)) > /dev/null && python3 "$ROOT/scripts/random_layers.py" "$WORK/random.in" "$WORK/random.bin" > /dev/null || cannot "隨機層產生失敗"
# 長的一層：37177 個週期，0.4 毫秒。殺到一半的機會才夠大。
python3 - "$ROOT" "$WORK/long.bin" <<'PY' || cannot "產生長的一層失敗"
import struct, sys
sys.path[:0] = [sys.argv[1] + "/scripts", sys.argv[1] + "/scripts/golden"]
from random_layers import Layer, save
from report_npu import geometry, layer_cost
layer = {"type": "max_pool", "filter": (6, 6), "stride": (1, 1), "padding": "same", "act": (-128, 127)}
cycles = layer_cost(geometry(layer, (32, 32, 1))[0], (8192, 8192, 8192, 256), 8)["total"]
same = bytes([5]) * 1024
save(sys.argv[2], [Layer(0, 32, 32, 1, 0, 32, 32, 1, cycles, 0, struct.pack("<II7i", 3, 28, 6, 6, 1, 1, 1, -128, 127), same, same)])
PY
KO="$("$ROOT/scripts/build_driver.sh" "$WORK/normal")" || exit 1
KO_DEBUG="$("$ROOT/scripts/build_driver.sh" --debug "$WORK/debug")" || exit 1
FILES=(--npu "$LIB" --timeout 300 --file "/stress=$WORK/stress" --file "/cnn.bin=$WORK/cnn.bin" --file "/random.bin=$WORK/random.bin" --file "/long.bin=$WORK/long.bin")
NORMAL=("${FILES[@]}" --file "/bitexact_npu.ko=$KO")
DEBUG=("${FILES[@]}" --file "/bitexact_npu.ko=$KO_DEBUG" --debug --append kmemleak=on)
run() { echo "exec=/stress,$1,/long.bin,$SEED,$2"; }  # run <題目檔> <名稱=次數,…>
said() { grep -E '^(share|waits|kill|hang|killhang): ' "$WORK/out" | sed 's/^/      /' || true; }  # 把數字也印出來

echo "--- 種子 $SEED"
expect "一顆 CPU：8 支程式同時各 700 層；殺掉 $((2 * FEWER)) 支" 0 '^PASS  殺掉之後送出的第一層就對' "${NORMAL[@]}" "$WORK/tool" load "$(run /cnn.bin share=8,kill=$FEWER)" unload; said
expect "四顆 CPU：8 支程式同時各 700 層；殺掉 $((2 * ROUNDS)) 支" 0 '^PASS  殺掉之後送出的第一層就對' "${NORMAL[@]}" --qemu "-smp 4" "$WORK/tool" load "$(run /cnn.bin share=8,kill=$ROUNDS)" unload cat=/proc/interrupts; said
has "真的有四顆" 'CPU0 +CPU1 +CPU2 +CPU3'
expect "四顆 CPU、會抓錯的核心：沒有警告，沒有漏掉記憶體" 0 '^leaks: none' "${DEBUG[@]}" --qemu "-smp 4" "$WORK/tool" load "$(run /cnn.bin share=8,kill=$FEWER)" unload dmaleft leaks; said
expect "1000 個隨機層，4 支程式同時各做一遍：和 NumPy 相同" 0 '^share: 4 programs, 4000 layers, 0 wrong' "${NORMAL[@]}" --qemu "-smp 4" "$WORK/tool" load "$(run /random.bin share=4)"; said
for kernel in NORMAL DEBUG; do
    declare -n opts="$kernel"
    expect "NPU 卡住一次（${kernel,,}）：只有那一層逾時" 0 '^hang: 800 layers, 1 timed out, 0 wrong' "${opts[@]}" --qemu "-smp 4 -global bitexact-npu.x-test-hang=100" "$WORK/tool" load=timeout_ms=1000 "$(run /cnn.bin hang=4)" unload
    expect "NPU 卡住時殺掉送出的程式（${kernel,,}）：馬上結束，下一層照常" 0 '^PASS  之後的第一層就對' "${opts[@]}" --qemu "-smp 4 -global bitexact-npu.x-test-hang=1" "$WORK/tool" load "$(run /cnn.bin killhang=1)" unload
done

echo "--- 故意寫錯"
# wrong <說明> <要看到的> <做哪幾項> <原本的字> <換成什麼>…：在四顆 CPU 上跑，一定要看得出來
wrong() {
    local name="$1" want="$2" items="$3"; shift 3
    rm -rf "$WORK/src"; cp -r "$ROOT/linux/driver" "$WORK/src"
    python3 -c 'import sys
f = sys.argv[1]; s = open(f).read()
for a, b in zip(sys.argv[2::2], sys.argv[3::2]):
    assert s.count(a) == 1, a
    s = s.replace(a, b)
open(f, "w").write(s)' "$WORK/src/npu_hw.c" "$@"
    expect "$name" 1 "$want" "${FILES[@]}" --file "/bitexact_npu.ko=$("$ROOT/scripts/build_driver.sh" --src "$WORK/src" "$WORK/src/out")" --qemu "-smp 4" "$WORK/tool" load "$(run /cnn.bin "$items")"
}
DELAY=('#include <linux/dma-mapping.h>' $'#include <linux/delay.h>\n#include <linux/dma-mapping.h>')
wrong "被殺掉之後沒有先讓 NPU 停下來" '^FAIL  殺掉別人的時候' kill=300 $'		bitexact_npu_reset(npu);\n		/* 別的 CPU' '		/* 別的 CPU'
wrong "後到的先做" '^FAIL  先來先做' share=8 'list_add_tail(&turn->node, &npu->queue);' 'list_add(&turn->node, &npu->queue);'
# 下面這種平常很難碰到：把那個空隙拉長，才每次都看得到。
wrong "沒有等別的 CPU 把中斷處理完（處理函式放慢 300 微秒）" '^FAIL  殺掉' kill=500 "${DELAY[@]}" '	complete(&npu->done);' '	udelay(300); complete(&npu->done);' '		synchronize_irq(npu->irq);' ''
finish
