#!/usr/bin/env bash
# tests/test_linux_probe.sh — Step 48：核心照裝置樹找到 NPU，驅動讀出 ID；故意寫錯時，檢查工具說得出是哪一行。
#
# 用法：tests/test_linux_probe.sh <libbitexact_npu.so>
# 用哪一份 QEMU、核心：同 scripts/run_linux.sh。兩份核心都要（平常的與 --debug 的）。
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail
NEED_DEBUG=1 OUTER_LIMIT=180
source "$(dirname "${BASH_SOURCE[0]}")/linux_lib.sh"
LIB="${1:-}"
command -v sparse > /dev/null || cannot "沒有 sparse（apt 的 sparse）"
[[ -f "$LIB" ]] || cannot "用法：tests/test_linux_probe.sh <libbitexact_npu.so>"

guest tool "$ROOT/linux/tests/module_tool.c"
declare -A KO
KO[normal]="$("$ROOT/scripts/build_driver.sh" "$WORK/normal")" || exit 1
KO[debug]="$("$ROOT/scripts/build_driver.sh" --debug "$WORK/debug")" || exit 1

# checkpatch 是核心自己的風格檢查。中文註解一個字算三個位元組，行寬的那一條不適用。
CHECKPATCH="$KERNEL/linux-dev/scripts/checkpatch.pl"
if perl "$CHECKPATCH" --no-tree --strict --ignore LONG_LINE,LONG_LINE_COMMENT,LONG_LINE_STRING -q -f "$ROOT"/linux/driver/*.[ch] > "$WORK/out" 2> "$WORK/err"; then
    pass "checkpatch：核心的程式風格"; else fail "checkpatch：核心的程式風格"; fi

if "$ROOT/scripts/build_driver.sh" --check "$WORK/check" > "$WORK/out" 2> "$WORK/err"; then
    pass "sparse：暫存器只經過 readl、writel"; else fail "sparse：暫存器只經過 readl、writel"; fi

MINOR="$(($(sed -nE 's/^#define NPU_VERSION_RESET (0x[0-9a-f]+)u$/\1/p' "$ROOT/include/bitexact/npu/regs.h") & 0xff))"  # 現在的規格是 1.幾
FOUND="bitexact-npu 10010000\.npu: bit-exact NPU, version 1\.$MINOR, 8 x 8 MACs"
CLAIMED='^10010000-10010fff : 10010000\.npu'
for kernel in normal debug; do
    opts=(--file "/bitexact_npu.ko=${KO[$kernel]}")
    leaks=()
    if [[ "$kernel" == debug ]]; then opts+=(--debug --timeout 150 --append kmemleak=on); leaks=(dmaleft leaks); fi
    npu=(--npu "$LIB" "${opts[@]}")
    echo "--- $kernel"
    expect "載入：找到 NPU，印出版本；暫存器的位址記在驅動名下" 0 "$FOUND" "${npu[@]}" "$WORK/tool" load bound cat=/proc/iomem
    has "/proc/iomem 看得到" "$CLAIMED"
    expect "卸載再載入 100 次，再卸載：位址還回去了${leaks:+，也沒有漏掉記憶體}" 0 'result 0' "${npu[@]}" "$WORK/tool" load reload=100 unload cat=/proc/iomem "${leaks[@]}"
    hasnt "/proc/iomem 看不到了" "$CLAIMED"
    if [[ "$(grep -cE "$FOUND" "$WORK/out")" == 101 ]]; then pass "…每一次都找到了"; else fail "…每一次都找到了"; fi
    expect "ID 不對：說出原因，不接手，核心沒事" 0 'not a bit-exact NPU: ID is 0x12345678, expected 0x4e505530' \
        --qemu "-global bitexact-npu.x-test-id=0x12345678" "${npu[@]}" "$WORK/tool" load unbound cat=/proc/iomem unload "${leaks[@]}"
    hasnt "拿到的位址還回去了" "$CLAIMED"
    expect "板子上沒有 NPU：模組載得進來，probe 沒有被叫" 0 'result 0' "${opts[@]}" "$WORK/tool" load unbound unload
    hasnt "驅動一個字都沒說" 'bitexact-npu'
done

echo "--- 載入的方法"
expect "--module：init 先載入，再跑程式" 0 "$FOUND" --npu "$LIB" --module "${KO[normal]}" "$WORK/tool" bound
expect "給錯核心的模組：核心拒絕，init 說出來" 1 'cannot load /lib/modules/bitexact_npu.ko: Exec format error' --module "${KO[debug]}"
expect "沒有這個模組 → 2" 2 '找不到 /nothing.ko' --module /nothing.ko
expect "NPU 的函式庫是壞的 → 說出 QEMU 說的話" 1 'invalid ELF header|file too short' --npu "${KO[normal]%.ko}.mod"

# --- 會抓錯的工具自己有沒有在抓：故意改壞驅動 -------------------------------------
# mutate <名稱> <要插進 probe 的一行>：回傳改壞的 .ko 在 $BAD，那一行的行號在 $LINE
mutate() {
    rm -rf "$WORK/bad"; cp -r "$ROOT/linux/driver" "$WORK/bad"
    LINE="$(($(grep -n '^	npu->dev = dev;$' "$WORK/bad/npu_main.c" | cut -d: -f1) + 1))"
    sed -i "${LINE}i\\	$1" "$WORK/bad/npu_main.c"
    BAD="$("$ROOT/scripts/build_driver.sh" --debug --src "$WORK/bad" "$WORK/bad/out")"
}
echo "--- 故意寫錯"
cp -r "$ROOT/linux/driver" "$WORK/raw"
sed -i 's/readl(npu->regs + NPU_ID_OFFSET)/*(u32 *)npu->regs/' "$WORK/raw/npu_main.c"
rc=0; "$ROOT/scripts/build_driver.sh" --check --src "$WORK/raw" "$WORK/raw/out" > "$WORK/out" 2> "$WORK/err" || rc=$?
if [[ "$rc" == 1 ]] && grep -q "npu_main.c:[0-9]*:.*__iomem" "$WORK/err"; then pass "直接用指標讀暫存器：sparse 抓到"; else fail "直接用指標讀暫存器：sparse 抓到（結束碼 $rc）"; fi
broken npu_main.c 'minor < 4' "minor < $((MINOR + 1))"  # 把門檻提高，現在的 NPU 就成了「太舊的」
expect "NPU 的版本太舊（沒有 DMA 視窗）：說出原因，不接手" 0 "NPU version 1\.$MINOR is not supported" --debug --npu "$LIB" --file "/bitexact_npu.ko=$BAD" "$WORK/tool" load unbound cat=/proc/iomem unload
hasnt "拿到的位址還回去了" "$CLAIMED"
mutate '{ u8 *p = kmalloc(13, GFP_KERNEL); if (p) p[13] = 1; kfree(p); }'
expect "多寫一個位元組：KASAN 當場抓到" 1 'KASAN: slab-out-of-bounds in bitexact_npu_probe' --debug --npu "$LIB" --file "/bitexact_npu.ko=$BAD" "$WORK/tool" load
has "指得出是哪一行（$LINE）" "bitexact_npu_probe at .*/npu_main\.c:$LINE\$"
has "程式自己的結束碼是 0：只看它會以為沒事" '^init: result 0$'
mutate 'if (!kmalloc(77, GFP_KERNEL)) return -ENOMEM;'
expect "配了記憶體忘了還：kmemleak 找到" 1 '^leaks: FOUND' --debug --timeout 150 --append kmemleak=on --npu "$LIB" --file "/bitexact_npu.ko=$BAD" "$WORK/tool" load unload leaks
has "說得出是在 probe 裡配的" 'platform_probe'
finish
