#!/usr/bin/env bash
# tests/test_regress.sh — scripts/regress.sh 的結束碼契約。
#
# 把 repo 的工作目錄複製到暫存目錄，在副本裡故意弄壞東西再跑副本的 regress.sh，
# 確認真的失敗會變成結束碼 1、量不到會變成 2，不會被吞成 0。
# 副本設 REGRESS_INNER=1（不再遞迴跑本測試）與 REGRESS_COMPILERS=gcc（省時間）。
#
# 結束碼：0 = 全過、1 = 有情境沒過。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
PASSED=0
FAILED=0

# fresh_copy <name>：本地 clone 一份（保留歷史：教學章的節錄要用 git show 取釘住的 commit），
# 再把目前工作目錄裡 git 認得的檔案（含尚未 commit 的修改）蓋上去。
fresh_copy() {
    local dst="$WORK/$1"
    git clone -q --shared "$ROOT" "$dst"
    # 用 tar 搬（cp --parents 遇到 clone 已有的 dotfile 會報 File exists）。
    # 子模組（third_party/riscv-tests）不搬：副本裡它保持未初始化，裡面的檔案不是這個 repo 的。
    (cd "$ROOT" && git ls-files -co --exclude-standard -z |
        grep -zv '^third_party/' | tar --null -T - -cf -) | tar -xf - -C "$dst"
    git -C "$dst" add -A
    echo "$dst"
}

# 副本都不建 RTL（這裡測的是回歸腳本，不是 RTL；每份副本少編兩分鐘）。
# expect <name> <want_rc> <dir> <pattern> [KEY=VALUE...] [regress.sh 的參數...]
expect() {
    local name="$1" want="$2" dir="$3" pat="$4"
    shift 4
    local out rc=0
    # 其餘的參數：KEY=VALUE 是環境變數，-- 開頭的交給 regress.sh。
    local envs=() args=() a
    for a in "$@"; do
        if [[ "$a" == --* || ${#args[@]} -gt 0 ]]; then args+=("$a"); else envs+=("$a"); fi
    done
    out="$(env REGRESS_INNER=1 REGRESS_COMPILERS=gcc REGRESS_CMAKE_ARGS=-DBITEXACT_RTL=OFF ${envs[@]+"${envs[@]}"} bash "$dir/scripts/regress.sh" ${args[@]+"${args[@]}"} 2>&1)" || rc=$?
    if [[ "$rc" == "$want" ]] && grep -qE -- "$pat" <<<"$out"; then
        echo "PASS  $name"
        PASSED=$((PASSED + 1))
    else
        echo "FAIL  $name（結束碼 $rc，期待 $want；輸出要有 /$pat/）"
        sed 's/^/    | /' <<<"$out" | tail -n 25
        FAILED=$((FAILED + 1))
    fi
}

# 1. 沒弄壞 → 0
d="$(fresh_copy ok)"
expect "完好的 repo → 結束碼 0" 0 "$d" "^PASS +unit-gcc"

# 2. 建置失敗（語法錯誤）→ 1，指出 build-gcc
d="$(fresh_copy build_broken)"
echo 'this is not C++;' >> "$d/src/main.cpp"
expect "建置失敗 → 結束碼 1" 1 "$d" "^FAIL +build-gcc"

# 3. 單元測試失敗 → 1，指出 unit-gcc 與失敗的測試名
d="$(fresh_copy test_broken)"
cat >> "$d/test/test_smoke.cpp" <<'CPP'
TEST(Smoke, DeliberatelyBroken) { EXPECT_EQ(1, 2); }
CPP
expect "單元測試失敗 → 結束碼 1" 1 "$d" "^FAIL +unit-gcc.*DeliberatelyBroken"

# 4. 有檔案是 CRLF → 1，指出 line-endings
d="$(fresh_copy crlf)"
printf 'x\r\n' > "$d/crlf.txt"
git -C "$d" add crlf.txt
expect "CRLF 檔案 → 結束碼 1" 1 "$d" "^FAIL +line-endings"

# 4b. 測試清單是空的（有人拿掉了 gtest_discover_tests）→ 1，不能因為「0 個測試失敗」就 PASS
d="$(fresh_copy no_tests)"
sed -i '/gtest_discover_tests/d' "$d/test/CMakeLists.txt"
expect "沒有任何測試 → 結束碼 1" 1 "$d" "^FAIL +unit-gcc"

# 5. 量不到（找不到 cmake）→ 2
d="$(fresh_copy no_cmake)"
expect "找不到 cmake → 結束碼 2" 2 "$d" "cmake" REGRESS_CMAKE=/nonexistent/cmake

# 6. 子模組沒有初始化（副本裡本來就是空的）→ 2，提示 git submodule update
d="$(fresh_copy no_submodule)"
expect "子模組沒有初始化 → 結束碼 2" 2 "$d" "git submodule update" REGRESS_INNER=0

# 7. --only（Step 19）：只跑指定的項目，最後印總表
d="$(fresh_copy only)"
expect "--only 只跑指定的項目、印總表" 0 "$d" "^總表" --only line-endings,book
out="$(env REGRESS_INNER=1 REGRESS_COMPILERS=gcc REGRESS_CMAKE_ARGS=-DBITEXACT_RTL=OFF bash "$d/scripts/regress.sh" --only line-endings 2>&1 || true)"
if grep -qE '^PASS +line-endings' <<<"$out" && ! grep -qE 'build-gcc|env-check-tests' <<<"$out"; then
    echo "PASS  --only 之外的項目不跑也不列"; PASSED=$((PASSED + 1))
else
    echo "FAIL  --only 之外的項目不跑也不列"; sed 's/^/    | /' <<<"$out" | tail -n 20; FAILED=$((FAILED + 1))
fi

# 8. --only 不認得的項目、不認得的參數 → 2
expect "--only 不認得的項目 → 結束碼 2" 2 "$d" "不認得的項目.*no-such-item" --only line-endings,no-such-item
expect "不認得的參數 → 結束碼 2" 2 "$d" "用法" --bogus

# 8b. --only 列了建置之後的項目卻沒列建置：自動補上建置，不能拿舊的執行檔測
out="$(env REGRESS_INNER=1 REGRESS_COMPILERS=gcc REGRESS_CMAKE_ARGS=-DBITEXACT_RTL=OFF bash "$d/scripts/regress.sh" --only diff-trace-tests 2>&1 || true)"
if grep -qE '^PASS +build-gcc' <<<"$out" && grep -qE '^PASS +diff-trace-tests' <<<"$out"; then
    echo "PASS  --only 建置之後的項目會自動補上建置"; PASSED=$((PASSED + 1))
else
    echo "FAIL  --only 建置之後的項目會自動補上建置"; sed 's/^/    | /' <<<"$out" | tail -n 20; FAILED=$((FAILED + 1))
fi
# 8c. --quick 排除的編譯器：說清楚是被排除，不是名字打錯
expect "--quick 排除的項目 → 結束碼 2、說明被排除" 2 "$d" "build-clang.*被 --quick 或 REGRESS_COMPILERS 排除" REGRESS_COMPILERS= --quick --only build-clang

# 9. --quick：慢的項目在總表裡標成略過
expect "--quick 把慢的項目標成略過" 0 "$d" "regress-self-test +略過（--quick）" --quick --only line-endings,regress-self-test

# 10. --group（Step 43）：qemu 那一組不需要 Spike、Verilator，也不跑 core 的項目
out="$(env PATH=/usr/bin:/bin REGRESS_INNER=1 bash "$d/scripts/regress.sh" --group qemu --only qemu-build-tests 2>&1)" && rc=0 || rc=$?
if [[ "$rc" == 0 ]] && grep -qE '^PASS +qemu-build-tests' <<<"$out" && ! grep -qE 'line-endings|build-gcc' <<<"$out"; then
    echo "PASS  --group qemu 只跑 QEMU 的項目，不需要 Spike 與 Verilator"; PASSED=$((PASSED + 1))
else
    echo "FAIL  --group qemu 只跑 QEMU 的項目，不需要 Spike 與 Verilator（結束碼 $rc）"
    sed 's/^/    | /' <<<"$out" | tail -n 20; FAILED=$((FAILED + 1))
fi
expect "--only 只有 Linux 的項目 → 自己知道是那一組，不需要 Spike" 0 "$d" "linux-build-tests +PASS" PATH=/usr/bin:/bin --only linux-build-tests
expect "--only 橫跨 qemu 與 linux 兩組 → 也不需要 Spike" 0 "$d" "linux-build-tests +PASS" PATH=/usr/bin:/bin --only qemu-build-tests,linux-build-tests
expect "不認得的組 → 結束碼 2" 2 "$d" "用法" --group bogus
expect "項目不在那一組 → 結束碼 2" 2 "$d" "不認得的項目.*line-endings" --group qemu --only line-endings
expect "--only 混用兩組的項目 → 兩組都跑" 0 "$d" "^PASS +qemu-build-tests" --only line-endings,qemu-build-tests

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
