# tests/linux_lib.sh — tests/test_linux_*.sh 共用的部分（Step 48）。用 source 讀進來，不能單獨執行。
#
# 讀進來就會檢查量不量得到（QEMU、要用的核心、編譯器），量不到就以結束碼 2 結束。讀之前可以先設：
#   NEED_DEBUG=1  也要會抓錯的那一份核心
#   OUTER_LIMIT=秒  expect 最多等多久（預設 90）；要比 run_linux.sh 的 --timeout 長
# 之後有：$RUN（scripts/run_linux.sh）、$WORK（暫存目錄，結束時刪掉）、pass、fail、expect、has、hasnt、guest、guest++、broken、finish。
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
RUN="$ROOT/scripts/run_linux.sh"
KERNEL="${BITEXACT_LINUX:-$HOME/.local/riscv-linux}"
cannot() { echo "無法量測：$1" >&2; exit 2; }
[[ -f "$KERNEL/Image" ]] || cannot "沒有核心，先跑 scripts/build_linux.sh"
[[ "${NEED_DEBUG:-0}" == 0 || -f "${BITEXACT_LINUX_DEBUG:-$HOME/.local/riscv-linux-debug}/Image" ]] || cannot "沒有除錯用的核心，先跑 scripts/build_linux.sh --debug"
[[ -x "${BITEXACT_QEMU:-$HOME/.local/qemu}/bin/qemu-system-riscv64" ]] || cannot "沒有 QEMU，先跑 scripts/build_qemu.sh"
command -v riscv64-linux-gnu-g++ > /dev/null || cannot "沒有 riscv64-linux-gnu-g++（apt 的 g++-riscv64-linux-gnu，會一起裝 gcc）"

PASSED=0; FAILED=0
WORK="$(mktemp -d)"; export TMPDIR="$WORK"  # run_linux.sh 的暫存檔也放這裡：最後找得出哪些 QEMU 是這次開的
trap 'rm -rf "$WORK"' EXIT
pass() { echo "PASS  $1"; PASSED=$((PASSED + 1)); }
fail() { echo "FAIL  $1"; { head -n 20 "$WORK/err"; tail -n 12 "$WORK/out"; } | cut -c 1-200 | sed 's/^/    | /'; FAILED=$((FAILED + 1)); }
# expect <說明> <結束碼> <stdout 或 stderr 要有的字> <run_linux.sh 的參數…>
expect() {
    local name="$1" want="$2" pat="$3" rc=0; shift 3
    # 上面再包一層：run_linux.sh 自己的逾時壞掉時，測試還是會結束。
    timeout "${OUTER_LIMIT:-90}" "$RUN" "$@" < /dev/null > "$WORK/out" 2> "$WORK/err" || rc=$?
    if [[ "$rc" == "$want" ]] && grep -qE -- "$pat" "$WORK/out" "$WORK/err"; then pass "$name"; else fail "$name（結束碼 $rc，應該是 $want；要有「$pat」）"; fi
}
# 上一次 expect 的輸出裡，還要有（不能有）什麼
has() { if grep -qE -- "$2" "$WORK/out" "$WORK/err"; then pass "…$1"; else fail "…$1（要有「$2」）"; fi; }
hasnt() { if ! grep -qE -- "$2" "$WORK/out" "$WORK/err"; then pass "…$1"; else fail "…$1（不能有「$2」）"; fi; }
guest() { riscv64-linux-gnu-gcc -static -O1 -Wall -Wextra -Werror -o "$WORK/$1" "${@:2}"; }  # <名稱> <原始碼…>：編一支客體的程式
# 同上，C++ 的程式：認得 repo 的標頭與和驅動共用的那一份
guest++() { riscv64-linux-gnu-g++ -std=c++20 -static -O1 -Wall -Wextra -Wconversion -Wsign-conversion -Werror -I"$ROOT/include" -I"$ROOT/linux/uapi" -o "$WORK/$1" "${@:2}"; }
# broken <驅動的檔案> <原本的字> <換成什麼>：複製一份驅動、改壞、給會抓錯的核心編。編好的在 $BAD。
broken() {
    rm -rf "$WORK/bad"; cp -r "$ROOT/linux/driver" "$WORK/bad"
    python3 -c 'import sys; f, a, b = sys.argv[1:]; s = open(f).read(); assert s.count(a) == 1, a; open(f, "w").write(s.replace(a, b))' "$WORK/bad/$1" "$2" "$3"
    BAD="$("$ROOT/scripts/build_driver.sh" --debug --src "$WORK/bad" "$WORK/bad/out")"
}
finish() {
    if ! pgrep -af "qemu-system-riscv64.*$WORK/" > "$WORK/left"; then pass "沒有殘留的 QEMU"; else cp "$WORK/left" "$WORK/out"; fail "沒有殘留的 QEMU"; fi
    echo "$(basename "$0" .sh)：$PASSED 過、$FAILED 沒過"
    [[ "$FAILED" == 0 ]]
}
