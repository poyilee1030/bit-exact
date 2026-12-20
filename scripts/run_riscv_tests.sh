#!/usr/bin/env bash
# scripts/run_riscv_tests.sh — 建出 riscv-tests 的 rv32ui-p、rv32um-p（Step 8）與 rv32mi-p，逐個用 bitexact run 跑，列出結果。
#
# 用法：scripts/run_riscv_tests.sh --bitexact <路徑> [--elf-dir <目錄>] [--max-insns N]
#   --bitexact   要測的 bitexact 執行檔
#   --elf-dir    不建 riscv-tests，改跑這個目錄裡的每一個檔案（給 tests/test_run_riscv_tests.sh 用）
#   --max-insns  每個測試的步數上限，預設 100000；跑滿還沒寫 tohost 算逾時（失敗）
#
# 建好之後把測試的路徑清單寫到 build/riscv-tests/tests.list（給 scripts/diff_spike.sh 用）。
#
# 結束碼：0 = 全部通過、1 = 有測試沒過、2 = 無法量測（用法錯誤、工具不在、建置失敗）。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/third_party/riscv-tests/isa"
OUT="$ROOT/build/riscv-tests"
BITEXACT=""
ELF_DIR=""
MAX=100000

die2() { echo "無法量測：$*" >&2; exit 2; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --bitexact) [[ $# -ge 2 ]] || die2 "--bitexact 後面要接路徑"; BITEXACT="$2"; shift 2 ;;
        --elf-dir) [[ $# -ge 2 ]] || die2 "--elf-dir 後面要接目錄"; ELF_DIR="$2"; shift 2 ;;
        --max-insns) [[ $# -ge 2 ]] || die2 "--max-insns 後面要接數字"; MAX="$2"; shift 2 ;;
        *) die2 "不認得的參數：$1（用法見腳本開頭）" ;;
    esac
done
[[ -n "$BITEXACT" ]] || die2 "要用 --bitexact 指定執行檔"
[[ -x "$BITEXACT" ]] || die2 "找不到可執行的 $BITEXACT（先建置）"
[[ "$MAX" =~ ^[1-9][0-9]*$ ]] || die2 "--max-insns 要是正整數：$MAX"

# 已知不跑的測試與理由（寫進 docs/baseline.md 的 Step 6）。
declare -A SKIP=(
    [rv32ui-p-ma_data]="需要硬體直接支援非對齊存取（Zicclsm）；本模型和 Spike 預設一樣是 trap（D11）"
)

# Makefrag 裡 <套件>_sc_tests = \ 之後、空行之前的名字。
suite_list() {
    awk -v n="$1_sc_tests" '$1==n {f=1; next} f && NF==0 {exit} f {for (i=1; i<=NF; i++) if ($i != "\\") print $i}' \
        "$SRC/$1/Makefrag"
}

TESTS=()
if [[ -n "$ELF_DIR" ]]; then
    [[ -d "$ELF_DIR" ]] || die2 "找不到目錄 $ELF_DIR"
    for f in "$ELF_DIR"/*; do [[ -f "$f" ]] && TESTS+=("$f"); done
    [[ ${#TESTS[@]} -gt 0 ]] || die2 "$ELF_DIR 裡沒有檔案"
else
    [[ -f "$SRC/Makefile" ]] || die2 "找不到 $SRC/Makefile（git submodule update --init --recursive）"
    [[ -f "$SRC/../env/p/riscv_test.h" ]] || die2 "riscv-tests 的 env 子模組是空的（git submodule update --init --recursive）"
    for t in make riscv64-unknown-elf-gcc; do
        command -v "$t" >/dev/null 2>&1 || die2 "找不到 $t"
    done
    names=()
    for s in rv32ui rv32um rv32mi; do
        while read -r n; do names+=("$s-p-$n"); done < <(suite_list "$s")
    done
    [[ ${#names[@]} -gt 0 ]] || die2 "Makefrag 裡讀不到測試清單"
    mkdir -p "$OUT"
    # 先清空上一次的清單：建置失敗時 diff_spike.sh 讀到空清單會回 2，不會拿舊的 ELF 去比。
    : > "$OUT/tests.list"
    # riscv-tests 的 Makefile 在目前目錄產生檔案：用 -C 在 build/ 底下建，子模組保持乾淨。
    if ! make -s -j"$(nproc)" -C "$OUT" -f "$SRC/Makefile" src_dir="$SRC" XLEN=32 \
        RISCV_PREFIX=riscv64-unknown-elf- "${names[@]}" >"$OUT/build.log" 2>&1; then
        tail -n 20 "$OUT/build.log" >&2
        die2 "riscv-tests 建置失敗（完整輸出在 $OUT/build.log）"
    fi
    for n in "${names[@]}"; do TESTS+=("$OUT/$n"); done
    # 建出來的清單（一行一個路徑）：scripts/diff_spike.sh --from-list 拿它來和 Spike 逐指令比對。
    printf '%s\n' "${TESTS[@]}" > "$OUT/tests.list"
fi

n_pass=0 n_fail=0 n_skip=0
failed=()
for t in "${TESTS[@]}"; do
    name="$(basename "$t")"
    if [[ -z "$ELF_DIR" && -n "${SKIP[$name]:-}" ]]; then
        printf 'SKIP     %s：%s\n' "$name" "${SKIP[$name]}"
        n_skip=$((n_skip + 1))
        continue
    fi
    rc=0
    out="$("$BITEXACT" run "$t" --max-insns "$MAX" 2>&1)" || rc=$?
    # 輸出裡的路徑換成測試名，比較好讀。
    echo "${out//"$t"/$name}"
    case "$rc" in
        0) n_pass=$((n_pass + 1)) ;;
        1) n_fail=$((n_fail + 1)); failed+=("$name") ;;
        *) die2 "bitexact run $name 回傳 $rc（載入失敗？）" ;;
    esac
done

echo
echo "通過 $n_pass、失敗 $n_fail、略過 $n_skip（共 ${#TESTS[@]}）${failed[*]:+；沒過：${failed[*]}}"
[[ "$n_fail" -eq 0 ]] || exit 1
exit 0
