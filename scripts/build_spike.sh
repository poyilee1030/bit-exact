#!/usr/bin/env bash
# scripts/build_spike.sh — 從原始碼建置參考模擬器 Spike（riscv-isa-sim），釘在固定的 commit。
#
# 用法：scripts/build_spike.sh [PREFIX]      （預設 PREFIX=$HOME/.local/spike）
#   建好之後把 PREFIX/bin 加進 PATH（docs/setup.md）。
#
# 冪等：PREFIX/.spike-commit 記著建好的 commit；和下面釘的一樣就直接結束（結束碼 0）。
# 結束碼：0 = 已建好、1 = 建置失敗、2 = 用法錯誤或缺工具。
set -euo pipefail

# 釘的版本（2026-12 查證，見 docs/planning-review.md）。要升級就改這兩行並重跑。
SPIKE_REPO="https://github.com/riscv-software-src/riscv-isa-sim.git"
SPIKE_COMMIT="54903acfd2d03341609eda9ceb103e01ccc0ec0b"

if [[ $# -gt 1 ]] || [[ "${1:-}" == -* ]]; then
    echo "用法：scripts/build_spike.sh [PREFIX]" >&2
    exit 2
fi
PREFIX="${1:-$HOME/.local/spike}"
STAMP="$PREFIX/.spike-commit"

# 冪等：已經建好同一個 commit 就直接結束（CI 的快取也靠這個判斷）。
if [[ -x "$PREFIX/bin/spike" && -f "$STAMP" && "$(cat "$STAMP")" == "$SPIKE_COMMIT" ]]; then
    echo "spike 已建好：$PREFIX/bin/spike（commit $SPIKE_COMMIT）"
    exit 0
fi

for t in git make g++ dtc; do
    if ! command -v "$t" >/dev/null 2>&1; then
        echo "缺少 $t；先照 docs/setup.md 裝好 apt 套件" >&2
        exit 2
    fi
done

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

echo "下載 riscv-isa-sim @ $SPIKE_COMMIT"
# 不用 git clone 最新版：上游每天都在改，釘住 commit 才能重現。
# init + fetch 指定的 commit，--depth 1 只抓那一個版本，不抓整段歷史。
git -C "$WORK" init -q src
git -C "$WORK/src" remote add origin "$SPIKE_REPO"
git -C "$WORK/src" fetch -q --depth 1 origin "$SPIKE_COMMIT"
git -C "$WORK/src" checkout -q FETCH_HEAD
# berkeley-softfloat-3 是 submodule；少了它 make 會找不到 softfloat.h。
git -C "$WORK/src" submodule update -q --init --depth 1

mkdir "$WORK/src/build"
cd "$WORK/src/build"
# 不用 Boost：只影響 Spike 的遠端除錯（--rbb-port）功能，本專案用不到。
../configure --prefix="$PREFIX" --without-boost --without-boost-asio --without-boost-regex > configure.log 2>&1 \
    || { tail -n 20 configure.log >&2; exit 1; }
make -j"$(nproc)" > build.log 2>&1 || { tail -n 30 build.log >&2; exit 1; }
make install > install.log 2>&1 || { tail -n 20 install.log >&2; exit 1; }

echo "$SPIKE_COMMIT" > "$STAMP"
"$PREFIX/bin/spike" --help 2>&1 | head -n 1 || true
echo "spike 已安裝到 $PREFIX/bin；記得把它加進 PATH"
