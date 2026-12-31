#!/usr/bin/env bash
# scripts/build_linux.sh — 從原始碼建 RISC-V 的 Linux 核心，釘在固定的版本，用 linux/configs/ 的小設定（Step 47、48）。
#
# 用法：scripts/build_linux.sh [--debug] [--work DIR] [PREFIX]     （預設 PREFIX=$HOME/.local/riscv-linux）
#       scripts/build_linux.sh [--debug] --check [PREFIX]          只檢查能不能建（已建好，或工具都在）；結束碼 0 或 2
#       scripts/build_linux.sh [--debug] --stamp                   只印「現在該有的版本」（commit 與設定的雜湊）
#   --debug     會抓錯的那一份：virt.config 再加上 debug.config（預設 PREFIX=$HOME/.local/riscv-linux-debug）
#   --work DIR  原始碼與中間檔留在 DIR，下次只重編改過的（改設定的時候用）；沒給就用暫存目錄，做完刪掉（約 2 GB）。
#               平常的與 --debug 的可以共用同一個 DIR：原始碼只抓一次，中間檔分開放
#
# 做法：抓釘住的 commit → tinyconfig（全部關掉）→ 加上 virt.config（與 debug.config）→ 確認每一項都還在 → 建核心映像。
# 裝好的東西：PREFIX/Image（核心映像）、PREFIX/config（完整的設定，給人看）、
#             PREFIX/linux-dev（編核心模組要的標頭、設定與工具，等於發行版的 linux-headers 套件；scripts/build_driver.sh 用）。
#
# 冪等：PREFIX/.linux-stamp 和 --stamp 印的一樣就直接結束。設定或這支腳本改了一個字，就會重建。
# 結束碼：0 = 已建好、1 = 建置失敗（含設定被默默拿掉）、2 = 用法錯誤或缺工具。
set -euo pipefail

# 釘的版本（2026-12 查證，見 docs/planning-review.md）。github.com/gregkh/linux 是長期版維護者的鏡像；
# 抓的是 commit，內容由雜湊保證，從哪裡抓都一樣。兩個環境變數只給 tests/test_build_linux.sh 用。
LINUX_TAG="v6.18.71"
LINUX_COMMIT="68322516d3972657bbf338e17fd1dcad276aa2ad"
REPO="${BUILD_LINUX_REPO:-https://github.com/gregkh/linux.git}"
COMMIT="${BUILD_LINUX_COMMIT:-$LINUX_COMMIT}"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
usage() { echo "用法：scripts/build_linux.sh [--debug] [--work DIR | --check] [PREFIX]　或　scripts/build_linux.sh [--debug] --stamp" >&2; exit 2; }
CONFIGS=(linux/configs/virt.config)
KIND=""  # 平常的那一份，或 -debug
WORK=""
MODE=build
while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug) KIND=-debug; CONFIGS+=(linux/configs/debug.config); shift ;;
        --stamp) MODE=stamp; shift ;;
        --check) MODE=check; shift ;;
        --work) [[ $# -ge 2 ]] || usage; WORK="$(realpath -m "$2")"; shift 2 ;;
        -*) usage ;;
        *) break ;;
    esac
done
[[ $# -le 1 ]] || usage
PREFIX="$(realpath -m "${1:-$HOME/.local/riscv-linux$KIND}")"

WANT="$COMMIT $(cd "$ROOT" && sha256sum "${CONFIGS[@]}" scripts/build_linux.sh | sha256sum | cut -c 1-16)"
if [[ "$MODE" == stamp ]]; then echo "$WANT"; exit 0; fi
if [[ -f "$PREFIX/Image" && -f "$PREFIX/.linux-stamp" && "$(cat "$PREFIX/.linux-stamp")" == "$WANT" ]]; then
    echo "核心已建好：$PREFIX/Image（$LINUX_TAG）"
    exit 0
fi

export ARCH=riscv CROSS_COMPILE=riscv64-linux-gnu-
for t in git make cc flex bison bc "${CROSS_COMPILE}gcc"; do
    if ! command -v "$t" >/dev/null 2>&1; then
        echo "缺少 $t；先照 docs/setup.md 的「RISC-V Linux」一節裝好 apt 套件" >&2
        exit 2
    fi
done
if [[ "$MODE" == check ]]; then exit 0; fi

if [[ -z "$WORK" ]]; then
    WORK="$(mktemp -d)"
    trap 'rm -rf "$WORK"' EXIT
fi
SRC="$WORK/src"
OUT="$WORK/build$KIND"
mkdir -p "$OUT"
echo "下載 Linux $LINUX_TAG @ $COMMIT"
if [[ ! -d "$SRC/.git" ]]; then git init -q "$SRC"; fi
if ! git -C "$SRC" cat-file -e "$COMMIT^{commit}" 2>/dev/null; then git -C "$SRC" fetch -q --depth 1 "$REPO" "$COMMIT" || { echo "下載失敗：$REPO" >&2; exit 1; }; fi
git -C "$SRC" checkout -q -f --detach "$COMMIT" || exit 1

# 核心會把建置的人、機器、時間寫進映像（uname -v）。固定下來，同樣的原始碼就建出同樣的東西。
export KBUILD_BUILD_USER=bitexact KBUILD_BUILD_HOST=bitexact KBUILD_BUILD_VERSION=1 KBUILD_BUILD_TIMESTAMP="2026-12-30"
export LOCALVERSION=  # 有設定（即使是空的），版本後面就不會多一個「+」（它看到的 git 沒有 tag）
kmake() { make -C "$SRC" O="$OUT" -j"$(nproc)" "$@" >> "$WORK/build.log" 2>&1; }
failed() { grep -m 20 -A 3 -E '(^|: )(fatal )?error:|^make.*\*\*\*' "$WORK/build.log" >&2 || tail -n 20 "$WORK/build.log" >&2; exit 1; }
: > "$WORK/build.log"
# tinyconfig 印出的設定，加上自己的接在後面：同一項寫兩次時後面的算數。olddefconfig 再把相依的補齊。
kmake tinyconfig || failed
(cd "$ROOT" && cat "${CONFIGS[@]}") > "$OUT/ours.config"
cat "$OUT/ours.config" >> "$OUT/.config"
kmake olddefconfig || failed
dropped="$(grep -E '^(CONFIG_|# CONFIG_[A-Z0-9_]+ is not set$)' "$OUT/ours.config" | while read -r line; do grep -qxF -- "$line" "$OUT/.config" || echo "  $line"; done)"
if [[ -n "$dropped" ]]; then
    echo "這些設定被核心的設定工具拿掉了，多半是相依的選項沒有開：" >&2
    echo "$dropped" >&2
    exit 1
fi
echo "建置核心（4 核心約 1 分鐘，--debug 約 2 分鐘）"
kmake Image modules || failed

mkdir -p "$PREFIX"
rm -f "$PREFIX/.linux-stamp"  # 裝到一半停掉，不能看起來像裝好了
install -m 644 "$OUT/arch/riscv/boot/Image" "$PREFIX/Image"
install -m 644 "$OUT/.config" "$PREFIX/config"
# 核心自己打包 linux-headers 用的腳本。它看到兩個編譯器不同（交叉編譯）時，會把 modpost 等工具也編成 riscv64 的，
# 那是給目標機器用的；我們在這台編模組，所以告訴它兩個相同，留下已經編好的。
rm -rf "$PREFIX/linux-dev"
kmake run-command KBUILD_RUN_COMMAND="CC=same HOSTCC=same \$(srctree)/scripts/package/install-extmod-build $PREFIX/linux-dev" || failed
echo "$WANT" > "$PREFIX/.linux-stamp"
echo "核心已安裝到 $PREFIX/Image（$(stat -c %s "$PREFIX/Image") 位元組）"
