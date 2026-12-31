#!/usr/bin/env bash
# scripts/check_host_env.sh — 檢查這台機器能不能開發 bit-exact。
#
# 每一項印一行：PASS／FAIL／WARN、項目名、實際版本或原因。
# 缺什麼就明講缺什麼、怎麼裝。不修改系統、不自動安裝。
#
# 結束碼：0 = 沒有 FAIL、1 = 有 FAIL、2 = 用法錯誤。
# 新機器的安裝步驟見 docs/setup.md。
set -euo pipefail

usage() {
    echo "用法：scripts/check_host_env.sh [-h|--help]"
    echo "檢查 bit-exact 的開發環境。結束碼 0 = 全過、1 = 有 FAIL、2 = 用法錯誤。"
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        -h | --help) usage; exit 0 ;;
        *) echo "未知參數：$1" >&2; usage >&2; exit 2 ;;
    esac
done

# 最低版本：低於這些就 FAIL。查證來源見 docs/planning-review.md。
MIN_GCC=12          # C++20 的語言功能（<bit>、consteval、概念）
MIN_CLANG=16
MIN_CMAKE=3.22
MIN_NINJA=1.10
MIN_GTEST=1.11
MIN_SYSTEMC="2.3.4"
MIN_PYTHON=3.11  # scripts/gen_regs.py 用 3.11 起內建的 tomllib（Step 14）
MIN_NUMPY=1.24
MIN_RV_GCC=12
MIN_VERILATOR=5.050  # covergroup 從 5.050 起支援（Phase 7）；apt 的 5.020 不夠（D80）
WANT_UBUNTU=24.04

N_FAIL=0
N_WARN=0
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# 暫存檔都放這裡；腳本不管從哪裡結束都會清掉。
TMP_ROOT="$(mktemp -d)"
trap 'rm -rf "$TMP_ROOT"' EXIT

pass() { printf 'PASS  %-28s %s\n' "$1" "$2"; }
warn() { printf 'WARN  %-28s %s\n' "$1" "$2"; N_WARN=$((N_WARN + 1)); }
fail() { printf 'FAIL  %-28s %s\n' "$1" "$2"; N_FAIL=$((N_FAIL + 1)); }

have() { command -v "$1" >/dev/null 2>&1; }

# 從一段文字裡取出第一個 x.y 或 x.y.z 形式的版本號。
first_version() { grep -oE '[0-9]+\.[0-9]+(\.[0-9]+)?' | head -n 1 || true; }

# version_of <指令> [參數]：印出那個指令自報的版本號，讀不到就印空字串。
# 版本指令本身失敗時（例如壞掉的 pyenv shim 結束碼 127）不能讓 set -e 中斷整支腳本，
# 所以 || true 要包住指令本身，不只是包住後面的 grep。
version_of() { { "$@" 2>&1 || true; } | first_version; }

# version_ge A B：A >= B 時成功。
version_ge() {
    [[ "$(printf '%s\n%s\n' "$2" "$1" | sort -V | head -n 1)" == "$2" ]]
}

# check_version <項目> <指令> <最低版本> <安裝提示> [版本參數]
check_version() {
    local name="$1" cmd="$2" min="$3" hint="$4" flag="${5:---version}"
    if ! have "$cmd"; then
        fail "$name" "找不到 $cmd；安裝：$hint"
        return
    fi
    local ver
    ver="$(version_of "$cmd" "$flag")"
    if [[ -z "$ver" ]]; then
        fail "$name" "讀不出 $cmd 的版本"
    elif version_ge "$ver" "$min"; then
        pass "$name" "$ver"
    else
        fail "$name" "$ver（需要 >= $min）；安裝：$hint"
    fi
}

# --- 作業系統 ------------------------------------------------------------
if have lsb_release; then
    os_ver="$(lsb_release -rs 2>/dev/null || true)"
    os_desc="$(lsb_release -ds 2>/dev/null || true)"
    if [[ "$os_ver" == "$WANT_UBUNTU" ]]; then
        pass "os" "$os_desc"
    else
        warn "os" "${os_desc:-未知}（CI 用 Ubuntu $WANT_UBUNTU，版本不同時結果可能不同）"
    fi
else
    warn "os" "沒有 lsb_release，無法確認是不是 Ubuntu $WANT_UBUNTU"
fi

# --- 主機編譯器與建置工具 --------------------------------------------------
check_version "gcc"     gcc     "$MIN_GCC"   "sudo apt install build-essential"
check_version "g++"     g++     "$MIN_GCC"   "sudo apt install build-essential"
check_version "clang"   clang   "$MIN_CLANG" "sudo apt install clang"
check_version "clang++" clang++ "$MIN_CLANG" "sudo apt install clang"
check_version "cmake"   cmake   "$MIN_CMAKE" "sudo apt install cmake"
check_version "ninja"   ninja   "$MIN_NINJA" "sudo apt install ninja-build"
check_version "git"     git     "2.0"        "sudo apt install git"
check_version "make"    make    "4.0"        "sudo apt install make"   # 建 riscv-tests（Step 6）

# --- sanitizer：Debug 建置開 ASan + UBSan，兩個編譯器都要連得起來 -------------
# clang 的 sanitizer runtime 在另一個套件（libclang-rt-*-dev），沒裝時編譯會過、連結才失敗。
check_sanitizer() {
    local name="$1" cxx="$2" hint="$3"
    have "$cxx" || return 0   # 編譯器本身不在，上面已經 FAIL 過
    local tmp="$TMP_ROOT/$name"
    mkdir -p "$tmp"
    printf 'int main() { return 0; }\n' > "$tmp/t.cpp"
    if "$cxx" -fsanitize=address,undefined -o "$tmp/t" "$tmp/t.cpp" >"$tmp/log" 2>&1; then
        pass "$name" "-fsanitize=address,undefined 可以連結"
    else
        fail "$name" "-fsanitize=address,undefined 連結失敗（$(grep -m 1 -oE 'cannot find [^ ]+' "$tmp/log" || head -c 80 "$tmp/log")）；安裝：$hint"
    fi
}
check_sanitizer "sanitizer-gcc"   g++     "sudo apt install build-essential"
check_sanitizer "sanitizer-clang" clang++ "sudo apt install libclang-rt-18-dev（版本號對應 clang 的主版本）"

# --- GoogleTest（apt 的 libgtest-dev，靠 pkg-config 找） --------------------
if have pkg-config && gtest_ver="$(pkg-config --modversion gtest 2>/dev/null)" && [[ -n "$gtest_ver" ]]; then
    if version_ge "$gtest_ver" "$MIN_GTEST"; then
        pass "gtest" "$gtest_ver"
    else
        fail "gtest" "$gtest_ver（需要 >= $MIN_GTEST）；安裝：sudo apt install libgtest-dev"
    fi
else
    fail "gtest" "pkg-config 找不到 gtest；安裝：sudo apt install libgtest-dev pkg-config"
fi

# --- SystemC（Step 39，apt 的 libsystemc-dev）：看標頭裡的版本 ---------------
sc_h="$(echo '#include <sysc/kernel/sc_ver.h>' | g++ -E -x c++ -dM - 2>/dev/null || true)"
sc_ver="$(sed -nE 's/^#define SC_VERSION_(MAJOR|MINOR|PATCH) +([0-9]+).*/\1 \2/p' <<<"$sc_h" | sort | awk '{v[$1]=$2} END {if ("MAJOR" in v) print v["MAJOR"] "." v["MINOR"] "." v["PATCH"]}')"
if [[ -z "$sc_ver" ]]; then
    fail "systemc" "找不到；安裝：sudo apt install libsystemc-dev"
elif version_ge "$sc_ver" "$MIN_SYSTEMC"; then
    pass "systemc" "$sc_ver"
else
    fail "systemc" "$sc_ver（需要 >= $MIN_SYSTEMC）；安裝：sudo apt install libsystemc-dev"
fi

# --- RISC-V 交叉編譯器：不只看指令存在，要真的編出 ELF32 的 RISC-V 檔 -------
RV_HINT="sudo apt install gcc-riscv64-unknown-elf binutils-riscv64-unknown-elf"
if ! have riscv64-unknown-elf-gcc; then
    fail "riscv64-unknown-elf-gcc" "找不到；安裝：$RV_HINT"
else
    rv_ver="$(version_of riscv64-unknown-elf-gcc --version)"
    # 實際編一個最小的 RV32 組語檔：指令存在不代表它能產生 32 位元的程式
    # （套件名稱的 riscv64 只是預設目標，要靠 -march/-mabi 切到 RV32）。
    tmp="$TMP_ROOT/rv"
    mkdir -p "$tmp"
    cat > "$tmp/t.S" <<'EOF'
    .globl _start
_start:
    li   a0, 55
    mul  a1, a0, a0
1:  j    1b
EOF
    # -march=rv32im：32 位元整數指令（I）加乘除法（M）；-mabi=ilp32：int、long、指標都是 32 位元。
    # -nostdlib：不連 C 函式庫與啟動碼（這個工具鏈本來就沒有 C 函式庫，見 planning-review）。
    if ! riscv64-unknown-elf-gcc -march=rv32im -mabi=ilp32 -nostdlib -o "$tmp/t.elf" "$tmp/t.S" >"$tmp/log" 2>&1; then
        fail "riscv64-unknown-elf-gcc" "${rv_ver:-?}：用 -march=rv32im -mabi=ilp32 編譯失敗：$(head -n 1 "$tmp/log")"
    elif ! have riscv64-unknown-elf-readelf; then
        fail "riscv64-unknown-elf-gcc" "找不到 riscv64-unknown-elf-readelf，無法確認輸出；安裝：$RV_HINT"
    else
        # readelf -h 印 ELF 檔頭：Class 是 32／64 位元，Machine 是目標 CPU。兩個都要對。
        hdr="$(riscv64-unknown-elf-readelf -h "$tmp/t.elf" 2>&1 || true)"
        if ! grep -qE 'Class:[[:space:]]+ELF32' <<<"$hdr"; then
            fail "riscv64-unknown-elf-gcc" "${rv_ver:-?}：編出的不是 ELF32（是 $(grep -oE 'ELF[0-9]+' <<<"$hdr" | head -n 1 || echo 讀不到)）"
        elif ! grep -qE 'Machine:[[:space:]]+RISC-V' <<<"$hdr"; then
            fail "riscv64-unknown-elf-gcc" "${rv_ver:-?}：編出的 Machine 不是 RISC-V"
        elif [[ -z "$rv_ver" ]] || ! version_ge "$rv_ver" "$MIN_RV_GCC"; then
            fail "riscv64-unknown-elf-gcc" "${rv_ver:-?}（需要 >= $MIN_RV_GCC）"
        else
            pass "riscv64-unknown-elf-gcc" "$rv_ver（rv32im/ilp32 → ELF32 RISC-V）"
        fi
    fi
fi
# objdump 產生解碼向量（Step 3）；objcopy 把組譯好的測試程式轉成純二進位（Step 4）；
# nm、strip 產生 ELF 載入器測試的標準答案（Step 6）；readelf 讀入口位址給 Spike 差分比對（Step 7）。
for bin in objdump objcopy nm strip readelf; do
    tool="riscv64-unknown-elf-$bin"
    if have "$tool"; then
        b_ver="$(version_of "$tool" --version)"
        if [[ -n "$b_ver" ]]; then
            pass "$tool" "$b_ver"
        else
            fail "$tool" "讀不出版本；重新安裝：$RV_HINT"
        fi
    else
        fail "$tool" "找不到；安裝：$RV_HINT"
    fi
done

# --- 從原始碼建置的工具：Spike、Verilator ------------------------------------
# check_pin <項目> <指令> <腳本裡釘版本的變數> <建置腳本> <安裝目錄裡的紀錄檔>
# 版本字串看不出是哪個 commit，所以建置腳本在安裝目錄留了一個檔案記著它。
# 和腳本裡釘的 commit 比：不一樣或找不到就 WARN（驗收數字是用釘住的那一版量的）。
check_pin() {
    local name="$1" cmd="$2" var="$3" script="$4" stamp_name="$5" pin real stamp
    pin="$(grep -oE "$var=\"[0-9a-f]+\"" "$ROOT/$script" | cut -d'"' -f2 || true)"
    real="$(readlink -f "$(command -v "$cmd")")"
    stamp="$(dirname "$(dirname "$real")")/$stamp_name"
    if [[ ! -f "$stamp" ]]; then
        warn "$name" "找不到 $stamp：這個 $cmd 不是 $script 建的，無法確認版本"
    elif [[ "$(cat "$stamp")" != "$pin" ]]; then
        warn "$name" "$(cut -c 1-10 "$stamp") ≠ 釘住的 ${pin:0:10}；重跑 $script"
    else
        pass "$name" "${pin:0:10}（$script 釘住的版本）"
    fi
}
if have spike; then
    # spike --help 的第一行是版本，但結束碼不是 0。
    spike_ver="$(spike --help 2>&1 | head -n 1 || true)"
    pass "spike" "${spike_ver:-（讀不到版本）}"
    # Step 7 的逐指令比對要用釘住的那一版。
    check_pin "spike-commit" spike SPIKE_COMMIT scripts/build_spike.sh .spike-commit
else
    fail "spike" "找不到；Spike 要從原始碼建置，步驟見 docs/setup.md 的「Spike」一節"
fi
# RTL 模擬器（Step 20）：從原始碼建置，提示指向自己的腳本，不是 apt（那一版太舊）。
check_version "verilator" verilator "$MIN_VERILATOR" "跑 scripts/build_verilator.sh（docs/setup.md 的「Verilator」一節）"
if have verilator; then
    check_pin "verilator-commit" verilator VERILATOR_COMMIT scripts/build_verilator.sh .verilator-commit
fi
if have gtkwave; then
    pass "gtkwave" "$(version_of gtkwave --version)"
else
    warn "gtkwave" "找不到（只有看波形時要用）；安裝：sudo apt install gtkwave"
fi
check_version "dtc" dtc "1.4" "sudo apt install device-tree-compiler"
if have qemu-system-riscv32; then
    pass "qemu-system-riscv32" "$(version_of qemu-system-riscv32 --version)"
else
    warn "qemu-system-riscv32" "找不到（第二參考，非必要）；安裝：sudo apt install qemu-system-misc"
fi
# 帶著自己裝置的 QEMU（Step 43）：只有回歸的 qemu 那一組要用，所以缺了是 WARN。
# 紀錄檔裡除了 QEMU 的 commit，還有 qemu/ 內容的雜湊：改了裝置卻沒重建，這裡看得出來。
qemu_dir="${BITEXACT_QEMU:-$HOME/.local/qemu}"
if [[ ! -x "$qemu_dir/bin/qemu-system-riscv32" ]]; then
    warn "qemu-bitexact" "$qemu_dir 沒有（Phase 11 才要用）；跑 scripts/build_qemu.sh（docs/setup.md 的「QEMU」一節）"
elif [[ "$(cat "$qemu_dir/.qemu-stamp" 2>/dev/null)" != "$(bash "$ROOT/scripts/build_qemu.sh" --stamp)" ]]; then
    warn "qemu-bitexact" "$qemu_dir 不是現在的 qemu/ 建的；重跑 scripts/build_qemu.sh"
else
    pass "qemu-bitexact" "$(version_of "$qemu_dir/bin/qemu-system-riscv32" --version)（$qemu_dir）"
fi
# RISC-V 的 Linux（Step 47）：只有回歸的 linux 那一組要用，所以缺了是 WARN。
# 看 g++ 就好：apt 裝它的時候會一起裝 gcc。核心與驅動用 gcc，一般程式用 g++。
if have riscv64-linux-gnu-g++; then
    pass "riscv64-linux-gnu-g++" "$(version_of riscv64-linux-gnu-g++ --version)"
else
    warn "riscv64-linux-gnu-g++" "找不到（Phase 12 才要用）；安裝：sudo apt install g++-riscv64-linux-gnu"
fi
if have sparse; then
    pass "sparse" "$(version_of sparse --version)"
else
    warn "sparse" "找不到（核心模組的靜態檢查，Phase 12 才要用）；安裝：sudo apt install sparse"
fi
# check_linux <這一列的名字> <裝在哪裡> [--debug]
check_linux() {
    if [[ ! -f "$2/Image" ]]; then
        warn "$1" "$2 沒有（Phase 12 才要用）；跑 scripts/build_linux.sh${3:+ $3}（docs/setup.md 的「RISC-V Linux」一節）"
    elif [[ "$(cat "$2/.linux-stamp" 2>/dev/null)" != "$(bash "$ROOT/scripts/build_linux.sh" ${3:+"$3"} --stamp)" ]]; then
        warn "$1" "$2 不是現在的設定建的；重跑 scripts/build_linux.sh${3:+ $3}"
    else
        pass "$1" "$(cut -c 1-10 "$2/.linux-stamp")（$2）"
    fi
}
check_linux riscv-linux "${BITEXACT_LINUX:-$HOME/.local/riscv-linux}"
check_linux riscv-linux-debug "${BITEXACT_LINUX_DEBUG:-$HOME/.local/riscv-linux-debug}" --debug

# --- Python、NumPy、scikit-learn -------------------------------------------------------
check_version "python3" python3 "$MIN_PYTHON" "sudo apt install python3"
if have python3; then
    if np_ver="$(python3 -c 'import numpy; print(numpy.__version__)' 2>/dev/null)" && [[ -n "$np_ver" ]]; then
        if version_ge "$np_ver" "$MIN_NUMPY"; then
            pass "numpy" "$np_ver"
        else
            fail "numpy" "$np_ver（需要 >= $MIN_NUMPY）；安裝：sudo apt install python3-numpy"
        fi
    else
        fail "numpy" "import numpy 失敗；安裝：sudo apt install python3-numpy"
    fi
    # 只有重新產生入庫的量化模型與測試影像時要用（Step 13 的 model-reproducible 回歸項目）：digits 資料在它裡面。
    if sk_ver="$(python3 -c 'import sklearn; print(sklearn.__version__)' 2>/dev/null)" && [[ -n "$sk_ver" ]]; then
        pass "scikit-learn" "$sk_ver"
    else
        warn "scikit-learn" "import sklearn 失敗（只有重新產生 models/ 時要用；回歸的 model-reproducible 會失敗）；安裝：sudo apt install python3-sklearn"
    fi
fi

echo
echo "FAIL $N_FAIL、WARN $N_WARN"
if [[ "$N_FAIL" -ne 0 ]]; then
    echo "有項目沒過，照上面的提示或 docs/setup.md 補齊後再跑一次。"
    exit 1
fi
exit 0
