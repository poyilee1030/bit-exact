#!/usr/bin/env bash
# tests/test_linux_selftest.sh — Step 49：驅動自己準備記憶體、啟動 NPU、睡著等中斷，跑完的答案和 NumPy 相同。
# 還沒有一般程式參與：載入驅動時給參數 selftest=N，它自己跑 N 層。
#
# 用法：tests/test_linux_selftest.sh <libbitexact_npu.so>
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail
NEED_DEBUG=1 OUTER_LIMIT=180
source "$(dirname "${BASH_SOURCE[0]}")/linux_lib.sh"
LIB="${1:-}"
[[ -f "$LIB" ]] || cannot "用法：tests/test_linux_selftest.sh <libbitexact_npu.so>"

guest tool "$ROOT/linux/tests/module_tool.c"
# 小 CNN 的七層（六種都有），題目與答案由 NumPy 算。
python3 "$ROOT/scripts/cnn_layers.py" "$WORK/cnn.bin" > "$WORK/cnn.txt" || cannot "scripts/cnn_layers.py 失敗（要 NumPy：apt 的 python3-numpy）"
if grep -qx '7 層，2556 週期' "$WORK/cnn.txt"; then pass "題目：七層，合計 2556 週期（規格 9.1）"; else cp "$WORK/cnn.txt" "$WORK/out"; : > "$WORK/err"; fail "題目：七層，合計 2556 週期（規格 9.1）"; fi

# with <題目檔> <run_linux.sh 的其他選項…>：設好 $OPTS
with() { OPTS=(--npu "$LIB" --timeout 150 --file "/bitexact_npu.ko=$KO" --file "/lib/firmware/bitexact/selftest.bin=$1" "${@:2}"); }
for kernel in normal debug; do
    echo "--- $kernel"
    debug=()
    if [[ "$kernel" == debug ]]; then debug=(--debug); fi
    KO="$("$ROOT/scripts/build_driver.sh" "${debug[@]}" "$WORK/$kernel")" || exit 1
    with "$WORK/cnn.bin" "${debug[@]}"
    expect "六種層各跑一次：輸出、形狀、週期都對" 0 'selftest: 7 of 7 layers correct, 7 interrupts' "${OPTS[@]}" "$WORK/tool" load=selftest=7
    expect "連跑 1000 次，中斷剛好 1000 次" 0 'selftest: 1000 of 1000 layers correct, 1000 interrupts' "${OPTS[@]}" "$WORK/tool" load=selftest=1000 cat=/proc/interrupts
    has "輸出超出緩衝區的任何一端：NPU 拒絕，外面一個位元組都沒變" 'selftest: DMA window: one byte past either end is refused, nothing outside changed'
    has "/proc/interrupts 是 1004：一千層，加上試視窗的四次" ' 1004 +SiFive PLIC +13 .*10010000\.npu'
    with "$WORK/cnn.bin" "${debug[@]}" --qemu "-global bitexact-npu.x-test-hang=3"
    expect "第 3 層不回應：放棄、重設，後面的照樣對" 0 'selftest: 6 of 7 layers correct, 6 interrupts' "${OPTS[@]}" "$WORK/tool" load=selftest=7,timeout_ms=500 unload load=selftest=7
    has "說出等了多久、NPU 還在忙" 'no answer after 500 ms, status 0x1: resetting'
    has "是第 3 層（從 0 數起）" 'selftest: layer 2: error -110'
    has "重新載入之後七層都對" 'selftest: 7 of 7 layers correct'
    # NPU 的位址只有 32 位元，RAM 從 2 GiB 開始：4 GiB 的記憶體有一半它搆不到。
    with "$WORK/cnn.bin" "${debug[@]}" --qemu "-m 4G"
    expect "4 GiB 的記憶體：緩衝區仍然在 NPU 搆得到的地方" 0 'NPU sees it at 0x00000000[89a-f][0-9a-f]{7}$' "${OPTS[@]}" "$WORK/tool" load=selftest=7
    has "七層都對" 'selftest: 7 of 7 layers correct'
done

echo "--- 其他"
KO="$WORK/normal/bitexact_npu.ko"
with "$WORK/cnn.bin" --qemu "-global bitexact-npu.x-test-hang=4294967295"
expect "NPU 從頭到尾都不回應：連續 3 層之後就不再試，不會等 1000 次" 0 'selftest: 3 layers in a row without an answer, giving up' "${OPTS[@]}" "$WORK/tool" load=selftest=1000,timeout_ms=100 unload
# 規格第 8 節的上限：2^28 次比較。只有一個通道的最大池化，一個週期比一次，QEMU 裡要 2.7 秒。
python3 - "$ROOT" "$WORK/slow.bin" <<'PY' || cannot "產生最慢的一層失敗"
import struct, sys
sys.path[:0] = [sys.argv[1] + "/scripts", sys.argv[1] + "/scripts/golden"]
from random_layers import Layer, save
from report_npu import geometry, layer_cost
h, w, f = 64, 128, 181
layer = {"type": "max_pool", "filter": (f, f), "stride": (1, 1), "padding": "same", "act": (-128, 127)}
cycles = layer_cost(geometry(layer, (h, w, 1))[0], (8192, 8192, 8192, 256), 8)["total"]
assert 2**28 * 0.99 < cycles < 2**28 * 1.01, cycles
same = bytes([5]) * (h * w)
save(sys.argv[2], [Layer(0, h, w, 1, 0, h, w, 1, cycles, 0, struct.pack("<II7i", 3, 28, f, f, 1, 1, 1, -128, 127), same, same)])
PY
with "$WORK/slow.bin"
expect "規格允許的最慢一層：不會被當成沒有回應" 0 'selftest: 1 of 1 layers correct' "${OPTS[@]}" "$WORK/tool" load=selftest=1
# 答案錯了說得出來：把檔案的最後一個位元組（第 7 層最後一個輸出）改掉。
python3 -c 'import sys; b = bytearray(open(sys.argv[1], "rb").read()); b[-1] ^= 1; open(sys.argv[2], "wb").write(b)' "$WORK/cnn.bin" "$WORK/wrong.bin"
with "$WORK/wrong.bin"
expect "標準答案改掉一個位元組 → 說出第幾層、第幾個、是多少" 0 'selftest: layer 6: output byte 9 is -?[0-9]+, expected -?[0-9]+' "${OPTS[@]}" "$WORK/tool" load=selftest=7
has "只有那一層算錯" 'selftest: 6 of 7 layers correct'
head -c 700 "$WORK/cnn.bin" > "$WORK/cut.bin"
with "$WORK/cut.bin"
expect "題目檔被截斷 → 說出來，核心沒事" 0 'selftest: layer [0-9]+: bad data in selftest.bin: -22' "${OPTS[@]}" "$WORK/tool" load=selftest=7
expect "沒有題目檔 → 說出來，核心沒事" 0 'selftest: cannot read .*selftest.bin: -2' --npu "$LIB" --file "/bitexact_npu.ko=$KO" "$WORK/tool" load=selftest=7
echo "--- 故意寫錯"
broken npu_hw.c '	complete(&npu->done);' '	schedule_timeout_uninterruptible(1); complete(&npu->done);'
# 說完之後，核心有一半的機會整個停住（它已經壞了）：不必等滿 60 秒。
expect "在中斷處理函式裡睡覺：除錯的核心當場說" 1 'BUG: scheduling while atomic' --debug --timeout 25 --npu "$LIB" --file "/bitexact_npu.ko=$BAD" --file "/lib/firmware/bitexact/selftest.bin=$WORK/cnn.bin" "$WORK/tool" load=selftest=1
has "指得出是哪個函式" 'bitexact_npu_irq at .*/npu_hw\.c:[0-9]+$'
broken selftest.c '	bitexact_npu_buffer_free(npu, &buf);' ''
expect "緩衝區忘了還：DMA 除錯的清單上還有它" 1 'dmaleft: .*10010000\.npu coherent' --debug --npu "$LIB" --file "/bitexact_npu.ko=$BAD" --file "/lib/firmware/bitexact/selftest.bin=$WORK/cnn.bin" "$WORK/tool" load=selftest=1 unload dmaleft
window() {  # <說明> <改哪一行> <改成什麼> <selftest 說的話>
    broken npu_hw.c "$2" "$3"
    expect "$1" 0 "selftest: DMA window: $4" --debug --npu "$LIB" --file "/bitexact_npu.ko=$BAD" --file "/lib/firmware/bitexact/selftest.bin=$WORK/cnn.bin" "$WORK/tool" load=selftest=7
}
window "視窗的尾端多算一個位元組" 'BITEXACT_NPU_BUF_SIZE - 1);' 'BITEXACT_NPU_BUF_SIZE);' 'output at offset 261633: NPU error code 0, expected 5; 1 bytes outside changed'
window "忘了設視窗的開頭" '	npu_write(npu, NPU_DMA_BASE_OFFSET, base);' '' 'output at offset -1: NPU error code 0, expected 5; 1 bytes outside changed'
# 寫出去的是 256 個；有 3 個答案剛好等於原本填的 0xa5，看不出來。
window "忘了設視窗的尾端：緩衝區外面 253 個位元組變了" '	npu_write(npu, NPU_DMA_LIMIT_OFFSET, base + BITEXACT_NPU_BUF_SIZE - 1);' '' 'output at offset 261888: NPU error code 0, expected 5; 253 bytes outside changed'
has "七層的答案照樣都對：不特地去試，看不出來" 'selftest: 7 of 7 layers correct'
finish
