#!/usr/bin/env bash
# scripts/check_netlist.sh — 合成出來的網表，算的和 RTL 一樣嗎？（Step 55）
#
# 用法：scripts/check_netlist.sh [--layers N] [scripts/synth.py 的 --out 目錄] [工具目錄]
#   預設 build/synth55 與 ~/.local/synth；先跑過 scripts/synth.py。約 6 分鐘，大多在編譯。
#
# 面積和時脈是從網表量的。讀錯一行 SystemVerilog 的話，量到的就是另一個電路。所以把網表（10 萬個元件）交給
# Verilator，跑 test/rtl/ 裡原本給 RTL 的整層測試：小 CNN、DMA 視窗、隨機層。答案、週期、每一次搬運都要相同。
# SRAM 用 rtl/sram_1rw1r.sv 的行為描述（它們在網表裡是黑盒子）。斷言看的是 RTL 內部的名字，網表裡沒有，不掛。
#
# 結束碼：0 = 全部通過、1 = 有不同或編譯失敗、2 = 缺東西。
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LAYERS=40
if [[ "${1:-}" == --layers ]]; then LAYERS="${2:?--layers 後面要有數字}"; shift 2; fi
SYNTH="$(realpath -m "${1:-$ROOT/build/synth55}")"
TOOLS="$(realpath -m "${2:-$HOME/.local/synth}")"
OUT="$SYNTH/gate"
NET="$SYNTH/logic/net.v"
[[ -f "$NET" ]] || { echo "找不到 $NET；先跑 scripts/synth.py" >&2; exit 2; }
[[ -x "$TOOLS/bin/yosys" && -f "$TOOLS/lib/sky130_fd_sc_hd__tt_025C_1v80.lib" ]] || { echo "找不到 $TOOLS 裡的工具；先跑 scripts/build_synth.sh" >&2; exit 2; }
command -v verilator > /dev/null || { echo "找不到 verilator（docs/setup.md）" >&2; exit 2; }
INC="$(verilator --getenv VERILATOR_ROOT)/include"
JOBS="$(($(nproc) > 3 ? 3 : $(nproc)))"  # 一個編譯最多要 2 GB 記憶體

python3 "$ROOT/syn/gate_sim.py" "$NET" "$TOOLS" "$OUT"
rm -rf "${OUT:?}/verilated" "${OUT:?}/objects"
mkdir -p "$OUT/objects"
echo "Verilator 讀網表（2–3 分鐘）"
# 一個元件一個模組，Verilator 會說組合邏輯繞圈（同一個模組的不同位元）；它自己多算幾次就對，不是錯。
verilator --cc --prefix Vnpu_core --top-module npu_core --trace-fst --Mdir "$OUT/verilated" -O3 -Wno-fatal -Wno-lint -Wno-style -Wno-UNOPTFLAT \
    --timescale 1ns/1ps "$ROOT/rtl/npu_pkg.sv" "$OUT"/{npu_core.sv,net.v,cells.v,srams.sv} "$ROOT/rtl/sram_1rw1r.sv" > "$OUT/verilator.log" 2>&1 ||
    { tail -n 20 "$OUT/verilator.log" >&2; exit 1; }
echo "編譯（2–3 分鐘）"
make -s -C "$OUT/verilated" -f Vnpu_core.mk OPT_FAST=-O1 OPT_SLOW=-O0 OPT_GLOBAL=-O1 -j"$JOBS" > "$OUT/make.log" 2>&1 || { tail -n 20 "$OUT/make.log" >&2; exit 1; }
FLAGS=(-std=c++20 -O1 -w "-I$ROOT/include" "-I$ROOT/src" "-I$ROOT/test" "-I$ROOT/test/rtl" "-I$OUT/verilated" "-isystem$INC" "-isystem$INC/vltstd"
    -DVM_TRACE=1 -DVM_TRACE_FST=1 "-DBITEXACT_VERSION=\"gate\"" "-DBITEXACT_VECTOR_DIR=\"$ROOT/test/vectors\"" "-DBITEXACT_MODEL_DIR=\"$ROOT/models\"")
find "$ROOT/src" -name '*.cpp' ! -name 'main.cpp' ! -name 'rtl_engine.cpp' -print0 > "$OUT/sources"
printf '%s\0' "$ROOT"/test/rtl/{test_npu_core,test_npu_random}.cpp >> "$OUT/sources"
compile() { g++ "${@:2}" -c "$1" -o "$OBJ/$(basename "$1" .cpp).o"; }
export -f compile
OBJ="$OUT/objects" xargs -0 -P "$JOBS" -I{} bash -c 'compile "$@"' _ {} "${FLAGS[@]}" < "$OUT/sources"
g++ "$OUT"/objects/*.o "$OUT/verilated/libVnpu_core.a" "$OUT/verilated/libverilated.a" -lgtest_main -lgtest -lz -llz4 -lpthread -latomic -o "$OUT/gate_tests"
echo "跑整層的測試（隨機層 $LAYERS 層）"
cd "$OUT"
BITEXACT_RTL_LAYERS="$LAYERS" ./gate_tests > gate_tests.log 2>&1 || { grep -E "Failure|FAILED|第一個不同" gate_tests.log | head -n 20 >&2; exit 1; }
tail -n 2 gate_tests.log
