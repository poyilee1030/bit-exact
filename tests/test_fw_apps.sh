#!/usr/bin/env bash
# tests/test_fw_apps.sh — scripts/run_fw_apps.sh 與 bitexact run 的 console 輸出。
#
# 用法：tests/test_fw_apps.sh <bitexact 執行檔> <fw 建置目錄（有 *-O0.elf、*-O2.elf、host_*）>
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法量測。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SCRIPT="$ROOT/scripts/run_fw_apps.sh"
[[ $# -eq 2 ]] || { echo "用法：tests/test_fw_apps.sh <bitexact> <fw 建置目錄>" >&2; exit 2; }
BITEXACT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
FW="$(cd "$2" && pwd)"
[[ -x "$BITEXACT" ]] || { echo "無法量測：找不到 $BITEXACT" >&2; exit 2; }
[[ -x "$FW/host_crc32" ]] || { echo "無法量測：$FW 裡沒有 host_crc32（先建置）" >&2; exit 2; }

PASSED=0
FAILED=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

check() {
    local desc="$1" want="$2" patterns="$3"
    shift 3
    local out rc=0 ok=1 p
    out="$("$@" 2>&1)" || rc=$?
    [[ "$rc" == "$want" ]] || ok=0
    IFS='|' read -ra pats <<<"$patterns"
    for p in "${pats[@]}"; do
        [[ -z "$p" ]] && continue
        grep -qE -- "$p" <<<"$out" || { ok=0; echo "  輸出缺少：$p"; }
    done
    if [[ "$ok" == 1 ]]; then
        echo "PASS  $desc"; PASSED=$((PASSED + 1))
    else
        echo "FAIL  $desc（結束碼 $rc，期待 $want）"; sed 's/^/    | /' <<<"$out"; FAILED=$((FAILED + 1))
    fi
}

# bitexact run：console 的輸出在 stdout，PASS／FAIL 這些狀態在 stderr，兩者不混在一起。
check "bitexact run 的 stdout 只有程式印的字" 0 "" bash -c "
    out=\$('$BITEXACT' run '$FW/crc32-O2.elf' 2>/dev/null)
    [[ \"\$out\" == \"\$('$FW/host_crc32')\" ]]"
check "bitexact run 的狀態印在 stderr" 0 "PASS" bash -c "'$BITEXACT' run '$FW/crc32-O2.elf' 2>&1 >/dev/null"

check "三支程式 × -O0／-O2：模擬器 == x86 == Spike → 0" 0 \
    "SAME +crc32 -O0|SAME +matmul -O2|SAME +sort -O2|相同 6、不同 0" \
    bash "$SCRIPT" --bitexact "$BITEXACT" --fw-dir "$FW"

# 假的 bitexact：照常執行，但把輸出的第一個 '0' 改成 '9'。
cat > "$WORK/bad_bitexact" <<SH
#!/usr/bin/env bash
"$BITEXACT" "\$@" | sed '0,/0/s//9/'
exit \${PIPESTATUS[0]}
SH
chmod +x "$WORK/bad_bitexact"
check "模擬器的輸出和 x86 不同 → 1，印出差異" 1 "DIFF +crc32 -O0|^ *[-+].*crc32|不同 [1-9]" \
    bash "$SCRIPT" --bitexact "$WORK/bad_bitexact" --fw-dir "$FW" --no-spike

# 假的 bitexact：沒印任何狀態就當掉（像 sanitizer 中止）。要說出是哪一支、印出它的錯誤訊息，其他程式照跑。
cat > "$WORK/crash_bitexact" <<'SH'
#!/usr/bin/env bash
echo "AddressSanitizer: SEGV on unknown address" >&2
exit 139
SH
chmod +x "$WORK/crash_bitexact"
check "模擬器沒印狀態就當掉 → 1，說出哪一支和錯誤訊息" 1 \
    "FAIL +crc32 -O0：.*139.*SEGV|FAIL +sort -O2|不同 6" \
    bash "$SCRIPT" --bitexact "$WORK/crash_bitexact" --fw-dir "$FW" --no-spike

# 程式印的字寫不出去（磁碟滿）：不能報 PASS。
check "bitexact run 的輸出寫不出去 → 2" 2 "寫入.*失敗" \
    bash -c "'$BITEXACT' run '$FW/crc32-O2.elf' > /dev/full"

# 一支回傳 3 的程式：印的字兩邊一樣，但 main 回傳非 0 也要算失敗。
mkdir -p "$WORK/ret3"
cat > "$WORK/ret3.c" <<'C'
#include "fwlib.h"
int main(void) { fw_puts("hi\n"); return 3; }
C
for opt in O0 O2; do
    riscv64-unknown-elf-gcc -march=rv32im_zicsr -mabi=ilp32 -"$opt" -ffreestanding -nostdlib -nostartfiles \
        -fno-tree-loop-distribute-patterns -Wl,--no-warn-rwx-segments -I"$ROOT/fw/lib" -T "$ROOT/fw/link.ld" \
        -o "$WORK/ret3/ret3-$opt.elf" "$ROOT/fw/crt0.S" "$ROOT/fw/lib/print.c" "$ROOT/fw/lib/rv_console.c" \
        "$WORK/ret3.c" -lgcc
done
# x86 版用一個只印字的腳本代替：這個情境要測的是「模擬器上的 main 回傳非 0」。
printf '#!/usr/bin/env bash\necho hi\n' > "$WORK/ret3/host_ret3"
chmod +x "$WORK/ret3/host_ret3"
check "main 回傳 3 → 1，說出回傳值" 1 "FAIL +ret3 -O0.*回傳 3|FAIL +ret3 -O2" \
    bash "$SCRIPT" --bitexact "$BITEXACT" --fw-dir "$WORK/ret3" --no-spike
printf '#!/usr/bin/env bash\necho hi\nexit 3\n' > "$WORK/ret3/host_ret3"
check "x86 版回傳非 0 → 1" 1 "FAIL +ret3：x86 版回傳 3" \
    bash "$SCRIPT" --bitexact "$BITEXACT" --fw-dir "$WORK/ret3" --no-spike

check "沒有 --fw-dir → 2" 2 "--fw-dir" bash "$SCRIPT" --bitexact "$BITEXACT"
mkdir -p "$WORK/empty"
check "目錄裡沒有程式 → 2" 2 "沒有" bash "$SCRIPT" --bitexact "$BITEXACT" --fw-dir "$WORK/empty"

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
