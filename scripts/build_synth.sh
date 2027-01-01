#!/usr/bin/env bash
# scripts/build_synth.sh — 備好合成用的工具與元件庫，全部釘在固定的版本（Step 55）。
#
# 用法：scripts/build_synth.sh [PREFIX]      （預設 PREFIX=$HOME/.local/synth；4 核心約 30 分鐘，幾乎都在建 Yosys）
#   PREFIX/bin/yosys   合成：RTL → 元件庫裡的閘（ISC 授權，讀 SystemVerilog 的 slang 已經內建）
#   PREFIX/bin/sta     靜態時序分析：最長的路徑有多長（OpenSTA，GPL-3；只拿來執行，不放進這個 repo）
#   PREFIX/lib/*.lib   SkyWater 130 奈米的標準元件 sky130_fd_sc_hd（Apache-2.0）的兩個條件：
#                      tt_025C_1v80 是典型的晶片、25 °C、1.8 V；ss_100C_1v60 是慢的晶片、100 °C、1.6 V
#                      另外兩份是現成的 SRAM（OpenRAM 產生，Apache-2.0）：2 KB 與 1 KB 各一種，只有典型條件（Step 58）
#
# 元件庫一個檔 12 MB，授權允許放進來，但是不放：官方有完整的來源，這裡釘住 commit、組出來再核對雜湊。
#
# 冪等：PREFIX/.stamp 記著釘的版本，一樣就直接結束（CI 的快取也靠它）。
# 結束碼：0 = 備好了、1 = 建置失敗或雜湊不對、2 = 用法錯誤或缺工具。
set -euo pipefail

# 2026-12-31 查證，見 docs/planning-review.md。要升級就改這裡並重跑。
YOSYS_TAG="v0.72";            YOSYS_COMMIT="fef57373cb4dd79fa27f5f4d1e8e0fcbf8502026"
STA_COMMIT="a8e96b3dc34607c9bfaec1c408d101d4412278c5"   # 3.2.0，2026-12-31；這個專案不打 tag
CUDD_TAG="cudd-3.0.0";        CUDD_COMMIT="f54f533303640afd5dbe47a05ebeabb3066f2a25"
CELLS_COMMIT="ac7fb61f06e6470b94e8afdf7c25268f62fbd7b1" # google/skywater-pdk-libs-sky130_fd_sc_hd
PDK_COMMIT="7198cf647113f56041e02abf3eb623692820c5e1"   # google/skywater-pdk：把 JSON 組成 .lib 的腳本
SRAM_COMMIT="ebfbf5775c8cd433ad38a4d825e46c2275231511"  # efabless/sky130_sram_macros
declare -A SRAM_SHA=(
    [sky130_sram_2kbyte_1rw1r_32x512_8]="8656384775f5e10b44bed97b7193dd3188ce8cd60b7c8e02a5a4ad9e35ed03ba"
    [sky130_sram_1kbyte_1rw1r_32x256_8]="f36f91f35700d936c1c82aeaffed0084b938aceed60551588ae9a02cbd706f56"
)
declare -A LIB_SHA=(
    [tt_025C_1v80]="e064286ab5bbfe7bd6de13c4271205ee43305e56169387324da1c1e09f2fedde"
    [ss_100C_1v60]="5cf7ead9fe9eac51ce20618831f837e1904dbdb6f122d8f5805fa23275534eb2"
)

if [[ $# -gt 1 ]] || [[ "${1:-}" == -* ]]; then
    echo "用法：scripts/build_synth.sh [PREFIX]" >&2
    exit 2
fi
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="$(realpath -m "${1:-$HOME/.local/synth}")"
STAMP="$PREFIX/.stamp"
WANT="$YOSYS_COMMIT $STA_COMMIT $CUDD_COMMIT $CELLS_COMMIT $PDK_COMMIT"
# 每一份 .lib 都在、內容也對。壞掉的元件庫不會報錯，只會讓數字不對，所以每次都核對。
cells_ok() {
    local c
    for c in "${!LIB_SHA[@]}"; do
        echo "${LIB_SHA[$c]}  $PREFIX/lib/sky130_fd_sc_hd__$c.lib" | sha256sum -c --quiet - > /dev/null 2>&1 || return 1
    done
}
srams_ok() {
    local c
    for c in "${!SRAM_SHA[@]}"; do
        echo "${SRAM_SHA[$c]}  $PREFIX/lib/${c}_TT_1p8V_25C.lib" | sha256sum -c --quiet - > /dev/null 2>&1 || return 1
    done
}
mismatch() { echo ".lib 和釘住的不同：$(cd "$PREFIX/lib" && sha256sum ./*.lib)" >&2; exit 1; }

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
LOG="$WORK/log"
fail() { tail -n 30 "$LOG" >&2; echo "$1失敗" >&2; exit 1; }

# clone 網址 commit 目錄 [只要這些檔案…]：只抓那一個 commit。
clone() {
    local url="$1" commit="$2" dir="$3"
    shift 3
    git init -q "$dir"
    git -C "$dir" remote add origin "$url"
    if [[ $# -gt 0 ]]; then
        git -C "$dir" sparse-checkout set --no-cone "$@"
        git -C "$dir" fetch -q --depth 1 --filter=blob:none origin "$commit"
    else
        git -C "$dir" fetch -q --depth 1 origin "$commit"
    fi
    git -C "$dir" -c advice.detachedHead=false checkout -q FETCH_HEAD
    [[ "$(git -C "$dir" rev-parse HEAD)" == "$commit" ]]
}

# SRAM 的兩份 .lib 和工具無關：缺了只抓它們。
if ! srams_ok; then
    command -v git > /dev/null 2>&1 || { echo "缺少 git" >&2; exit 2; }
    echo "SRAM：抓兩份 .lib（整個 repo 有幾百 MB 的版圖，只拿要的檔案）"
    clone https://github.com/efabless/sky130_sram_macros.git "$SRAM_COMMIT" "$WORK/sram" '/*/*_TT_1p8V_25C.lib' > "$LOG" 2>&1 || fail "抓 SRAM "
    mkdir -p "$PREFIX/lib"
    for c in "${!SRAM_SHA[@]}"; do cp "$WORK/sram/$c/${c}_TT_1p8V_25C.lib" "$PREFIX/lib/"; done
    srams_ok || mismatch
fi

if [[ -x "$PREFIX/bin/yosys" && -x "$PREFIX/bin/sta" && -f "$STAMP" && "$(cat "$STAMP")" == "$WANT" ]] && cells_ok; then
    echo "合成工具已備好：$PREFIX（Yosys $YOSYS_TAG、OpenSTA ${STA_COMMIT:0:8}、sky130_fd_sc_hd）"
    exit 0
fi

for t in git cmake make g++ bison flex swig tclsh python3; do
    command -v "$t" > /dev/null 2>&1 || { echo "缺少 $t；先照 docs/setup.md 的合成那一節裝好 apt 套件" >&2; exit 2; }
done
for h in tcl8.6/tcl.h:tcl-dev eigen3/Eigen/Core:libeigen3-dev ffi.h:libffi-dev readline/readline.h:libreadline-dev FlexLexer.h:libfl-dev; do
    echo "#include <${h%%:*}>" | g++ -std=c++17 -include cstdio -x c++ -fsyntax-only - 2> /dev/null ||
        { echo "缺少 ${h%%:*}（apt 套件 ${h##*:}）；先照 docs/setup.md 的合成那一節裝好" >&2; exit 2; }
done

echo "元件庫：抓官方的時序資料，組成兩個條件的 .lib"
clone https://github.com/google/skywater-pdk-libs-sky130_fd_sc_hd.git "$CELLS_COMMIT" "$WORK/cells" \
    '/timing/*' '/cells/**/*common.lib.json' '/cells/**/definition.json' \
    '/cells/**/*tt_025C_1v80.lib.json' '/cells/**/*ss_100C_1v60.lib.json' > "$LOG" 2>&1 || fail "抓元件庫"
clone https://github.com/google/skywater-pdk.git "$PDK_COMMIT" "$WORK/pdk" '/scripts/python-skywater-pdk/**' > "$LOG" 2>&1 || fail "抓元件庫的腳本"
mkdir -p "$PREFIX/bin" "$PREFIX/lib"
for c in "${!LIB_SHA[@]}"; do
    PYTHONPATH="$WORK/pdk/scripts/python-skywater-pdk" python3 "$ROOT/syn/liberty.py" "$WORK/cells" "$c" -o "$PREFIX/lib" > "$LOG" 2>&1 || fail "組 $c 的 .lib "
done
cells_ok || mismatch
if [[ -x "$PREFIX/bin/yosys" && -x "$PREFIX/bin/sta" && -f "$STAMP" && "$(cat "$STAMP")" == "$WANT" ]]; then
    echo "工具原本就是釘住的版本，只重新組了元件庫"
    exit 0
fi

echo "OpenSTA：先建它要的 CUDD，再建它"
clone https://github.com/cuddorg/cudd.git "$CUDD_COMMIT" "$WORK/cudd" > "$LOG" 2>&1 || fail "抓 CUDD "
# 檔案的時間是 checkout 的時間，順序不對時 make 會想重跑 automake：照先後摸一遍。
(cd "$WORK/cudd" && touch aclocal.m4 && sleep 1 && touch configure config.h.in Makefile.in &&
    ./configure --prefix="$WORK/inst" && make -j"$(nproc)" && make install) > "$LOG" 2>&1 || fail "建 CUDD "
clone https://github.com/parallaxsw/OpenSTA.git "$STA_COMMIT" "$WORK/sta" > "$LOG" 2>&1 || fail "抓 OpenSTA "
{ cmake -S "$WORK/sta" -B "$WORK/sta/build" -DCMAKE_BUILD_TYPE=Release -DCUDD_DIR="$WORK/inst" &&
  cmake --build "$WORK/sta/build" -j"$(nproc)"; } > "$LOG" 2>&1 || fail "建 OpenSTA "
install "$WORK/sta/build/sta" "$PREFIX/bin/sta"

echo "Yosys $YOSYS_TAG：最久的一段"
clone https://github.com/YosysHQ/yosys.git "$YOSYS_COMMIT" "$WORK/yosys" > "$LOG" 2>&1 || fail "抓 Yosys "
{ git -C "$WORK/yosys" submodule update -q --init --depth 1 --recursive &&
  cmake -S "$WORK/yosys" -B "$WORK/yosys/build" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DYOSYS_ENABLE_UNIT_TESTS=OFF -DCMAKE_INSTALL_PREFIX="$PREFIX" &&
  cmake --build "$WORK/yosys/build" -j"$(nproc)" && cmake --install "$WORK/yosys/build"; } > "$LOG" 2>&1 || fail "建 Yosys "

echo "$WANT" > "$STAMP"
echo "合成工具備好了：$PREFIX"
