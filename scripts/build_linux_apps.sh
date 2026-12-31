#!/usr/bin/env bash
# scripts/build_linux_apps.sh — 編在 RISC-V Linux 上用 NPU 的程式 linux/apps/ → bxnpu_run（Step 52）。
#
# 用法：scripts/build_linux_apps.sh [--src 目錄] [輸出目錄]     （預設輸出 build/linux-apps）
#   --src  改用別的 linux/ 目錄（測試用：複製一份、故意改壞）
# 功能模型直接用 src/npu/ 的原始碼，和模擬器、QEMU 裡的 NPU 是同一份。靜態連結：客體裡沒有函式庫。
# 跑：scripts/run_linux.sh --npu 函式庫 --module 驅動.ko --file /model.bin=models/tiny_cnn.bin --file /images.bin=models/test_inputs.bin \
#         build/linux-apps/bxnpu_run --check /model.bin /images.bin
# 結束碼：0 = 編好（最後一行是執行檔的路徑）、1 = 編不過、2 = 用法錯誤、沒有編譯器。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/linux"
if [[ "${1:-}" == --src && $# -ge 2 ]]; then SRC="$2"; shift 2; fi
if [[ $# -gt 1 || "${1:-}" == -* ]]; then echo "用法：scripts/build_linux_apps.sh [--src 目錄] [輸出目錄]" >&2; exit 2; fi
OUT="${1:-$ROOT/build/linux-apps}"
CXX=riscv64-linux-gnu-g++
if ! command -v "$CXX" > /dev/null; then echo "找不到 $CXX；安裝：sudo apt install g++-riscv64-linux-gnu" >&2; exit 2; fi
mkdir -p "$OUT"
"$CXX" -std=c++20 -O2 -static -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror \
    -I"$ROOT/include" -I"$SRC/uapi" -I"$SRC/lib" -o "$OUT/bxnpu_run" \
    "$SRC/apps/bxnpu_run.cpp" "$SRC/lib/npu_session.cpp" "$ROOT"/src/npu/{model,conv,layers,quant}.cpp || exit 1
echo "$OUT/bxnpu_run"
