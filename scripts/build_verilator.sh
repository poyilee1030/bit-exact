#!/usr/bin/env bash
# scripts/build_verilator.sh — 從原始碼建置 RTL 模擬器 Verilator，釘在固定的版本。
#
# 用法：scripts/build_verilator.sh [PREFIX]      （預設 PREFIX=$HOME/.local/verilator）
#   建好之後把 PREFIX/bin 加進 PATH（docs/setup.md）。
#
# 為什麼不用 apt 的：Ubuntu 24.04 的 5.020 不支援 covergroup（Phase 7 要用），見 planning-review 的 D80。
#
# 冪等：PREFIX/.verilator-commit 記著建好的 commit；和下面釘的一樣就直接結束（結束碼 0）。
# 結束碼：0 = 已建好、1 = 建置失敗、2 = 用法錯誤或缺工具。
set -euo pipefail

# 釘的版本（2026-12 查證，見 docs/planning-review.md）。要升級就改這三行並重跑。
VERILATOR_REPO="https://github.com/verilator/verilator.git"
VERILATOR_TAG="v5.054"
VERILATOR_COMMIT="bbb60a403932a9f695cb6ff001ceb73de6ad9234"

if [[ $# -gt 1 ]] || [[ "${1:-}" == -* ]]; then
    echo "用法：scripts/build_verilator.sh [PREFIX]" >&2
    exit 2
fi
PREFIX="$(realpath -m "${1:-$HOME/.local/verilator}")"  # configure 只收絕對路徑
STAMP="$PREFIX/.verilator-commit"

# 冪等：已經建好同一個 commit 就直接結束（CI 的快取也靠這個判斷）。
if [[ -x "$PREFIX/bin/verilator" && -f "$STAMP" && "$(cat "$STAMP")" == "$VERILATOR_COMMIT" ]]; then
    echo "verilator 已建好：$PREFIX/bin/verilator（$VERILATOR_TAG，commit $VERILATOR_COMMIT）"
    exit 0
fi

for t in git make g++ autoconf flex bison perl python3 help2man; do
    if ! command -v "$t" >/dev/null 2>&1; then
        echo "缺少 $t；先照 docs/setup.md 裝好 apt 套件" >&2
        exit 2
    fi
done
# flex 產生的程式要 FlexLexer.h：它在 libfl-dev，不在 flex 裡。先查，不要等編譯到一半才失敗。
if ! echo '#include <FlexLexer.h>' | g++ -x c++ -fsyntax-only - 2>/dev/null; then
    echo "缺少 FlexLexer.h（apt 套件 libfl-dev）；先照 docs/setup.md 裝好" >&2
    exit 2
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

echo "下載 verilator $VERILATOR_TAG @ $VERILATOR_COMMIT"
# 抓 commit 而不是 tag：tag 可以被移到別的 commit，commit 不會變。
git -C "$WORK" init -q src
git -C "$WORK/src" remote add origin "$VERILATOR_REPO"
git -C "$WORK/src" fetch -q --depth 1 origin "$VERILATOR_COMMIT"
git -C "$WORK/src" checkout -q FETCH_HEAD

cd "$WORK/src"
# VERILATOR_ROOT 設著時，建置會跑去用那個目錄的檔案（官方安裝說明的第一個警告）。
unset VERILATOR_ROOT
autoconf > autoconf.log 2>&1 || { tail -n 20 autoconf.log >&2; exit 1; }
./configure --prefix="$PREFIX" > configure.log 2>&1 || { tail -n 20 configure.log >&2; exit 1; }
make -j"$(nproc)" > build.log 2>&1 || { tail -n 30 build.log >&2; exit 1; }
make install > install.log 2>&1 || { tail -n 20 install.log >&2; exit 1; }

echo "$VERILATOR_COMMIT" > "$STAMP"
"$PREFIX/bin/verilator" --version
echo "verilator 已安裝到 $PREFIX/bin；記得把它加進 PATH"
