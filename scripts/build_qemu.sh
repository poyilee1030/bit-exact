#!/usr/bin/env bash
# scripts/build_qemu.sh — 從原始碼建置 QEMU，釘在固定的版本，裡面多了 qemu/ 的裝置與板子（Step 43）。
#
# 用法：scripts/build_qemu.sh [--work DIR] [PREFIX]      （預設 PREFIX=$HOME/.local/qemu）
#       scripts/build_qemu.sh --check [PREFIX]           只檢查能不能建（已建好，或工具與套件都在）；結束碼 0 或 2
#       scripts/build_qemu.sh --stamp                    只印「現在該有的版本」（commit 與 qemu/ 內容的雜湊）
#   --work DIR  原始碼與中間檔留在 DIR，下次只重編改過的檔案（改 qemu/ 的時候用）；沒給就用暫存目錄，做完刪掉
#
# 為什麼不用 apt 的：接在固定位址上的裝置要和 QEMU 一起編（planning-review 的 D206）。
# 做法：抓釘住的 commit → 把 qemu/hw/ 放進它的 hw/bitexact/ → 套 qemu/patches/ → 只建 RISC-V 的兩個系統模擬器。
#
# 冪等：PREFIX/.qemu-stamp 和 --stamp 印的一樣就直接結束。qemu/ 或這支腳本改了一個字，就會重建。
# 結束碼：0 = 已建好、1 = 建置失敗（含 patch 套不上）、2 = 用法錯誤或缺工具。
set -euo pipefail

# 釘的版本（2026-12 查證，見 docs/planning-review.md）。github.com/qemu/qemu 是官方的鏡像；
# 抓的是 commit，內容由雜湊保證，從哪裡抓都一樣。兩個環境變數只給 tests/test_build_qemu.sh 用。
QEMU_TAG="v11.2.0"
QEMU_COMMIT="88504569ca0b866453260fbc01f7990bbbf40b47"
REPO="${BUILD_QEMU_REPO:-https://github.com/qemu/qemu.git}"
COMMIT="${BUILD_QEMU_COMMIT:-$QEMU_COMMIT}"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
usage() { echo "用法：scripts/build_qemu.sh [--work DIR | --check] [PREFIX]　或　scripts/build_qemu.sh --stamp" >&2; exit 2; }
WORK=""
STAMP_ONLY=0
CHECK_ONLY=0
while [[ $# -gt 0 ]]; do
    case "$1" in
        --stamp) STAMP_ONLY=1; shift ;;
        --check) CHECK_ONLY=1; shift ;;
        --work) [[ $# -ge 2 ]] || usage; WORK="$(realpath -m "$2")"; shift 2 ;;
        -*) usage ;;
        *) break ;;
    esac
done
[[ $# -le 1 ]] || usage
PREFIX="$(realpath -m "${1:-$HOME/.local/qemu}")"

# 雜湊包含檔名與內容；照位元組排序，和語系無關。
OURS="$(cd "$ROOT" && find qemu include/bitexact/npu/c_api.h scripts/build_qemu.sh -type f ! -name '*.md' -print0 | LC_ALL=C sort -z |
    xargs -0 sha256sum | sha256sum | cut -c 1-16)"
WANT="$COMMIT $OURS"
if [[ "$STAMP_ONLY" == 1 ]]; then echo "$WANT"; exit 0; fi

if [[ -x "$PREFIX/bin/qemu-system-riscv32" && -f "$PREFIX/.qemu-stamp" && "$(cat "$PREFIX/.qemu-stamp")" == "$WANT" ]]; then
    echo "qemu 已建好：$PREFIX/bin（$QEMU_TAG，qemu/ 的內容 $OURS）"
    exit 0
fi

for t in git ninja cc pkg-config python3; do
    if ! command -v "$t" >/dev/null 2>&1; then
        echo "缺少 $t；先照 docs/setup.md 的「QEMU」一節裝好 apt 套件" >&2
        exit 2
    fi
done
if ! pkg-config --exists glib-2.0; then
    echo "缺少 glib-2.0（apt 套件 libglib2.0-dev）；先照 docs/setup.md 的「QEMU」一節裝好" >&2
    exit 2
fi
# libfdt 沒有 pkg-config 的檔案，直接編編看。不用管線：cc 沒讀完就結束時，pipefail 會把 echo 的失敗算進來。
if ! cc -x c -fsyntax-only - <<<'#include <libfdt.h>' 2>/dev/null; then
    echo "缺少 libfdt.h（apt 套件 libfdt-dev）；先照 docs/setup.md 的「QEMU」一節裝好" >&2
    exit 2
fi

if [[ "$CHECK_ONLY" == 1 ]]; then exit 0; fi

if [[ -z "$WORK" ]]; then
    WORK="$(mktemp -d)"
    trap 'rm -rf "$WORK"' EXIT
fi
SRC="$WORK/src"
BUILD="$WORK/build"
mkdir -p "$BUILD"

# fetch_commit <目錄> <來源> <commit>：只抓那一個版本；已經有了就不連網路，只把檔案還原成原樣。
fetch_commit() {
    if [[ ! -d "$1/.git" ]]; then git init -q "$1"; fi
    if ! git -C "$1" cat-file -e "$3^{commit}" 2>/dev/null; then
        git -C "$1" fetch -q --depth 1 "$2" "$3"
    fi
    git -C "$1" checkout -q -f --detach "$3"
}
echo "下載 QEMU $QEMU_TAG @ $COMMIT"
fetch_commit "$SRC" "$REPO" "$COMMIT"
# QEMU 另外要一個子專案（鍵盤對照表，少了它設定不過）。版本寫在它自己的 .wrap 裡，改從 GitHub 的鏡像抓。
if [[ -f "$SRC/subprojects/keycodemapdb.wrap" ]]; then
    fetch_commit "$SRC/subprojects/keycodemapdb" https://github.com/qemu/keycodemapdb.git \
        "$(sed -n 's/^revision *= *//p' "$SRC/subprojects/keycodemapdb.wrap")"
fi

# 自己的檔案，加上 NPU 模型的 C 介面。只覆蓋內容變了的（時間不變，ninja 就不會重編）；刪掉的也要跟著刪。
OURS_FILES=("$ROOT"/qemu/hw/* "$ROOT/include/bitexact/npu/c_api.h")
mkdir -p "$SRC/hw/bitexact"
for f in "$SRC"/hw/bitexact/*; do
    if [[ -e "$f" && " ${OURS_FILES[*]##*/} " != *" $(basename "$f") "* ]]; then rm "$f"; fi
done
for f in "${OURS_FILES[@]}"; do
    cmp -s "$f" "$SRC/hw/bitexact/$(basename "$f")" || cp "$f" "$SRC/hw/bitexact/"
done
for p in "$ROOT"/qemu/patches/*.patch; do
    if ! git -C "$SRC" apply --whitespace=nowarn "$p"; then
        echo "套不上 ${p#"$ROOT"/}：QEMU 的版本換了？照新的原始碼重做這個 patch" >&2
        exit 1
    fi
done

# 預設全關，只開需要的：TCG（翻譯指令）、libfdt（裝置樹，用系統的）、HMP（在執行中問它「板子上有什麼」）。
# 不需要畫面、網路、音效。
FLAGS=(--target-list=riscv32-softmmu,riscv64-softmmu --without-default-features --enable-tcg --enable-fdt=system
       --enable-hmp --disable-docs --disable-tools --disable-download)
if [[ ! -f "$BUILD/build.ninja" || "$(cat "$BUILD/.flags" 2>/dev/null)" != "${FLAGS[*]}" ]]; then
    rm -rf "$BUILD" && mkdir "$BUILD" && cd "$BUILD"  # 選項換了就從頭設定，不沿用舊的中間檔
    "$SRC/configure" "${FLAGS[@]}" > configure.log 2>&1 || { tail -n 20 configure.log >&2; exit 1; }
    echo "${FLAGS[*]}" > .flags
fi
cd "$BUILD"
ninja qemu-system-riscv32 qemu-system-riscv64 > build.log 2>&1 || { grep -m 20 -A 5 -E '^FAILED|: (fatal )?error:' build.log >&2; exit 1; }

# 只裝用得到的：兩個執行檔，與開 Linux 要的 OpenSBI（QEMU 照執行檔的相對位置找 share/qemu）。
mkdir -p "$PREFIX/bin" "$PREFIX/share/qemu"
rm -f "$PREFIX/.qemu-stamp"  # 裝到一半停掉，不能看起來像裝好了
for t in riscv32 riscv64; do
    install -s -m 755 "qemu-system-$t" "$PREFIX/bin/"
    install -m 644 "$SRC/pc-bios/opensbi-$t-generic-fw_dynamic.bin" "$PREFIX/share/qemu/"
done
echo "$WANT" > "$PREFIX/.qemu-stamp"
"$PREFIX/bin/qemu-system-riscv32" --version | head -n 1
echo "qemu 已安裝到 $PREFIX/bin"
