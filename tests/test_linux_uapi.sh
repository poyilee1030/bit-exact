#!/usr/bin/env bash
# tests/test_linux_uapi.sh — Step 51：一般程式經 /dev/bitexact-npu 用 NPU。文件（docs/npu-uapi.md）的每一條都有一項檢查。
# 檢查寫在 linux/tests/uapi_test.cpp，在客體裡跑；這裡負責開機、換核心、最後看有沒有漏掉什麼。
#
# 用法：tests/test_linux_uapi.sh <libbitexact_npu.so>
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail
NEED_DEBUG=1 OUTER_LIMIT=330
source "$(dirname "${BASH_SOURCE[0]}")/linux_lib.sh"
LIB="${1:-}"
[[ -f "$LIB" ]] || cannot "用法：tests/test_linux_uapi.sh <libbitexact_npu.so>"

command -v riscv64-linux-gnu-g++ > /dev/null || cannot "沒有 riscv64-linux-gnu-g++（apt 的 g++-riscv64-linux-gnu）"
guest tool "$ROOT/linux/tests/module_tool.c"
guest++ uapi_test "$ROOT/linux/tests/uapi_test.cpp"
python3 "$ROOT/scripts/cnn_layers.py" "$WORK/cnn.bin" > /dev/null || cannot "scripts/cnn_layers.py 失敗（要 NumPy：apt 的 python3-numpy）"
ITEMS=info,layers,arguments,errors,mapping,fresh,two,random,memory,ownership

# items <幾項>：客體裡的每一項也列出來，並且數一數，少跑了哪一項看得見。
items() {
    grep -E '^(PASS|FAIL)  ' "$WORK/out" | sed 's/^/      /' || true
    local n; n="$(grep -c '^PASS  ' "$WORK/out" || true)"
    if [[ "$n" == "$1" ]]; then pass "…一共 $1 項"; else fail "…一共 $1 項（$n）"; fi
}
for kernel in normal debug; do
    echo "--- $kernel"
    debug=() opts=(--timeout 300 --file "/uapi_test=$WORK/uapi_test" --file "/cnn.bin=$WORK/cnn.bin") left=()
    if [[ "$kernel" == debug ]]; then debug=(--debug); opts+=(--debug --append kmemleak=on); left=(dmaleft leaks); fi
    KO="$("$ROOT/scripts/build_driver.sh" "${debug[@]}" "$WORK/$kernel")" || exit 1
    opts+=(--file "/bitexact_npu.ko=$KO")
    expect "文件的每一條都對，核心沒有抱怨，用完可以卸載${left:+，也沒有漏掉記憶體}" 0 '^PASS  不能從 /sys 單獨把驅動拿掉' \
        --npu "$LIB" "${opts[@]}" "$WORK/tool" load "exec=/uapi_test,/cnn.bin,$ITEMS" unload "${left[@]}"
    items 55
    expect "NPU 不回應、排隊時收到訊號" 0 '^PASS  ETIMEDOUT' \
        --npu "$LIB" "${opts[@]}" --qemu "-global bitexact-npu.x-test-hang=1" "$WORK/tool" load=timeout_ms=1500 "exec=/uapi_test,/cnn.bin,timeout" unload "${left[@]}"
    items 3
done
expect "板子上沒有 NPU" 0 '^PASS  ENOENT' "${opts[@]}" "$WORK/tool" load "exec=/uapi_test,/cnn.bin,absent"
echo "--- 故意寫錯"
broken npu_hw.c 'if (first || !wait_for_completion_interruptible(&turn->mine))' 'if (first || true)'
opts[-1]="/bitexact_npu.ko=$BAD"
expect "不排隊就用：兩支程式同時用，答案就錯了" 1 '^FAIL  兩支程式同時各送 1000 層' --npu "$LIB" "${opts[@]}" "$WORK/tool" load=timeout_ms=1000 "exec=/uapi_test,/cnn.bin,two"
broken chardev.c '	bitexact_npu_buffer_free(client->npu, &client->buf);' ''
expect "關檔時忘了還緩衝區：DMA 除錯的清單上還有" 1 '^dmaleft: .*10010000\.npu coherent' --npu "$LIB" "${opts[@]}" "$WORK/tool" load "exec=/uapi_test,/cnn.bin,info" unload dmaleft
finish
