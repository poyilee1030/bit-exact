#!/usr/bin/env bash
# tests/test_regress_locate.sh — 回歸失敗時的自動定位（Step 19、20、26）：六種突變，每一種都要讓 regress.sh 紅，
# 而且「定位」那一行指對出錯的地方（phase05 的驗收）。
#
# 做法和 tests/test_regress.sh 一樣：複製一份 repo，在副本裡改壞一個地方、跑副本的 regress.sh，改回來再改下一個。
# 六種共用同一份副本與建置目錄，所以後面五種只要增量建置。官方測試的子模組用連結指回原本的 repo（只讀）。
#   1. 改壞一條指令（SLTU 當成有號比較）→ 指出 riscv-tests 的哪一項、和 Spike 比第幾條指令不同
#   2. 改壞再量化的捨入（剛好一半時一律進位）→ 指出第一個不同的影像、層、座標，累加器相同、錯在再量化
#   3. 改壞 MAC 陣列的時序（skew 少一個週期）→ 指出架構模型和功能模型第一個不同的地方，累加器就不同
#   4. 韌體寫錯暫存器位址（IN_C 寫到 IN_W）→ 指出 NPU 回報的錯誤碼與第幾張、第幾層
#   5. RTL 延遲線的 <= 寫成 = → 靜態檢查指出哪一行；關掉那條警告，單元測試指出第幾列早了幾個週期
#   6. 改壞 RTL 的 PE（有號乘法變成無號）→ 指出 RTL 和功能模型第一個不同的影像、層、座標，累加器就不同、錯在乘加
#
# 結束碼：0 = 全過、1 = 有情境沒過、2 = 無法測試。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ -f "$ROOT/third_party/riscv-tests/isa/Makefile" ]] || { echo "無法測試：子模組沒有初始化" >&2; exit 2; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
PASSED=0
FAILED=0

# 一份副本：本地 clone（保留歷史，教學章要用），蓋上工作目錄裡 git 認得的檔案（含沒 commit 的修改）。
D="$WORK/repo"
git clone -q --shared "$ROOT" "$D"
(cd "$ROOT" && git ls-files -co --exclude-standard -z | grep -zv '^third_party/' | tar --null -T - -cf -) |
    tar -xf - -C "$D"
rm -rf "$D/third_party/riscv-tests"
ln -s "$ROOT/third_party/riscv-tests" "$D/third_party/riscv-tests"

# mutate <檔案> <原本的一行> <改成>：找不到原本的那一行就是測試本身過時了（算失敗，不默默通過）。
mutate() {
    python3 - "$D/$1" "$2" "$3" <<'PY'
import sys
path, old, new = sys.argv[1:4]
s = open(path).read()
if old not in s:
    sys.exit(f"突變沒發生：{path} 裡找不到「{old}」")
open(path, "w").write(s.replace(old, new, 1))
PY
}
# 改回工作目錄裡的版本（含沒 commit 的修改），不是 clone 的 HEAD。
restore() { cp "$ROOT/$1" "$D/$1"; }

# expect <名稱> <--only 的項目> <要紅的項目> <定位行要符合的樣式…>
expect() {
    local name="$1" only="$2" red="$3"
    shift 3
    local out rc=0 ok=1 p
    out="$(env REGRESS_INNER=1 REGRESS_COMPILERS=gcc bash "$D/scripts/regress.sh" --only "$only" 2>&1)" || rc=$?
    [[ "$rc" == 1 ]] || ok=0
    grep -qE "^FAIL +$red " <<<"$out" || ok=0
    for p in "$@"; do
        grep -qE -- "$p" <<<"$out" || { ok=0; echo "  輸出缺少：$p"; }
    done
    if [[ "$ok" == 1 ]]; then
        echo "PASS  $name"
        # 定位那幾行（regress.sh 縮排 8 格印在失敗那一項的 log 摘要後面）
        sed -n '/^        定位：/,/^[^ ]/p' <<<"$out" | grep -E '^        ' | head -n 12 | sed 's/^        /    | /'
        PASSED=$((PASSED + 1))
    else
        echo "FAIL  $name（結束碼 $rc，期待 1；要紅的項目 $red）"
        sed 's/^/    | /' <<<"$out" | tail -n 40
        FAILED=$((FAILED + 1))
    fi
}

# 1. 指令
mutate src/hart.cpp "case Op::SLTU: write_rd(d.rd, a < b ? 1 : 0); break;" \
    "case Op::SLTU: write_rd(d.rd, as_signed(a) < as_signed(b) ? 1 : 0); break;  // 突變"
expect "改壞 SLTU → 指出 rv32ui-p-sltu 與 Spike 的第一個分歧" "build-gcc,riscv-tests" riscv-tests \
    "定位：rv32ui-p-sltu" "和 Spike 逐指令比：第 [0-9]+ 條" "pc=0x8000[0-9a-f]{4}"
restore src/hart.cpp

# 2. 再量化的捨入
mutate src/npu/quant.cpp "return (x >> exponent) + (remainder > threshold ? 1 : 0);" \
    "return (x >> exponent) + (remainder >= threshold ? 1 : 0);  // 突變"
expect "改壞再量化的捨入 → 指出第一個不同的層與座標，錯在再量化" "build-gcc,e2e-cnn" e2e-cnn \
    "定位：影像 [0-9]+ 第 [0-9]+ 層 [a-z_0-9]+ 座標 \\(" "累加器相同、輸出不同：錯在再量化" "NumPy 的再量化"
restore src/npu/quant.cpp

# 3. MAC 陣列的時序
mutate src/npu/mac_array.cpp "const auto p = static_cast<int64_t>(t - s) - r;" \
    "const auto p = static_cast<int64_t>(t - s) - (r > 0 ? r - 1 : 0);  // 突變"
expect "改壞 MAC 陣列的時序 → 指出架構模型與功能模型的第一個差異" "build-gcc,cycle-vs-functional" cycle-vs-functional \
    "定位：架構模型和功能模型.*影像 [0-9]+ 第 [0-9]+ 層" "累加器就不同：錯在乘加" "模型算的"
restore src/npu/mac_array.cpp

# 4. 韌體的暫存器位址
mutate fw/drivers/npu.c "NPU_REG(NPU_IN_C_OFFSET) = job->c;" "NPU_REG(NPU_IN_W_OFFSET) = job->c; /* 突變 */"
expect "韌體寫錯暫存器位址 → 指出 NPU 回報的錯誤狀態" "build-gcc,npu-fw" npu-fw \
    "定位：韌體收到 NPU 的錯誤碼 4（SHAPE）：第 0 張第 0 層"
restore fw/drivers/npu.c

# 5. RTL：延遲線的非阻塞指定（<=）寫成阻塞指定（=）。靜態檢查先抓到；單元測試說得出早了幾個週期。
#    建置本身也開 -Wall，所以第二次在副本裡關掉這條警告，才跑得到單元測試。
mutate rtl/skew_delay.sv "stage[0] <= d[r];" "stage[0] = d[r];  // 突變"
mutate rtl/skew_delay.sv "stage[i] <= stage[i-1];" "stage[i] = stage[i-1];  // 突變"
expect "RTL 的 <= 寫成 = → 靜態檢查指出哪一行" "rtl-lint" rtl-lint \
    "定位：skew_delay\.sv:[0-9]+：BLKSEQ"
mutate rtl/skew_delay.sv "module skew_delay" "/* verilator lint_off BLKSEQ */ module skew_delay"
expect "關掉那條警告 → RTL 的單元測試指出第幾列早了幾個週期" "build-gcc,rtl-unit" rtl-unit \
    "定位：SkewDelay\.[A-Za-z]+：週期 [0-9]+、第 [0-9]+ 列：應該晚 [0-9]+ 個週期，實際只晚 [0-9]+ 個"
restore rtl/skew_delay.sv

# 6. RTL 的乘加：接上模擬器之後，整個小 CNN 就是它的測試
mutate rtl/pe.sv "PSUM_W'(w) * PSUM_W'(x_in)" "PSUM_W'(\$unsigned(w)) * PSUM_W'(x_in)"
expect "改壞 RTL 的有號乘法 → 指出 RTL 與功能模型的第一個差異，錯在乘加" "build-gcc,rtl-e2e" rtl-e2e \
    "定位：RTL 和功能模型第一個不同：影像 [0-9]+ 第 [0-9]+ 層 [a-z_0-9]+ 座標 \\(" "累加器就不同：錯在乘加" "模型算的"
restore rtl/pe.sv

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
