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

# expect <name> <want_rc> <dir> <pattern> [env...]
expect() {
    local name="$1" want="$2" dir="$3" pat="$4"
    shift 4
    local out rc=0
    out="$(env REGRESS_INNER=1 REGRESS_COMPILERS=gcc "$@" bash "$dir/scripts/regress.sh" 2>&1)" || rc=$?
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

echo
echo "通過 $PASSED、失敗 $FAILED"
[[ "$FAILED" -eq 0 ]]
