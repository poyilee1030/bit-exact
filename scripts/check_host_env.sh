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
MIN_PYTHON=3.10
MIN_NUMPY=1.24
MIN_RV_GCC=12
WANT_UBUNTU=24.04

N_FAIL=0
N_WARN=0

pass() { printf 'PASS  %-28s %s\n' "$1" "$2"; }
warn() { printf 'WARN  %-28s %s\n' "$1" "$2"; N_WARN=$((N_WARN + 1)); }
fail() { printf 'FAIL  %-28s %s\n' "$1" "$2"; N_FAIL=$((N_FAIL + 1)); }

have() { command -v "$1" >/dev/null 2>&1; }

# 從一段文字裡取出第一個 x.y 或 x.y.z 形式的版本號。
first_version() { grep -oE '[0-9]+\.[0-9]+(\.[0-9]+)?' | head -n 1 || true; }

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
    ver="$("$cmd" "$flag" 2>&1 | first_version)"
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

# --- sanitizer：Debug 建置開 ASan + UBSan，兩個編譯器都要連得起來 -------------
# clang 的 sanitizer runtime 在另一個套件（libclang-rt-*-dev），沒裝時編譯會過、連結才失敗。
check_sanitizer() {
    local name="$1" cxx="$2" hint="$3"
    have "$cxx" || return 0   # 編譯器本身不在，上面已經 FAIL 過
    local tmp
    tmp="$(mktemp -d)"
    printf 'int main() { return 0; }\n' > "$tmp/t.cpp"
    if "$cxx" -fsanitize=address,undefined -o "$tmp/t" "$tmp/t.cpp" >"$tmp/log" 2>&1; then
        pass "$name" "-fsanitize=address,undefined 可以連結"
    else
        fail "$name" "-fsanitize=address,undefined 連結失敗（$(grep -m 1 -oE 'cannot find [^ ]+' "$tmp/log" || head -c 80 "$tmp/log")）；安裝：$hint"
    fi
    rm -rf "$tmp"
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

# --- RISC-V 交叉編譯器：不只看指令存在，要真的編出 ELF32 的 RISC-V 檔 -------
RV_HINT="sudo apt install gcc-riscv64-unknown-elf binutils-riscv64-unknown-elf"
if ! have riscv64-unknown-elf-gcc; then
    fail "riscv64-unknown-elf-gcc" "找不到；安裝：$RV_HINT"
else
    rv_ver="$(riscv64-unknown-elf-gcc --version 2>&1 | first_version)"
    tmp="$(mktemp -d)"
    cat > "$tmp/t.S" <<'EOF'
    .globl _start
_start:
    li   a0, 55
    mul  a1, a0, a0
1:  j    1b
EOF
    if ! riscv64-unknown-elf-gcc -march=rv32im -mabi=ilp32 -nostdlib -o "$tmp/t.elf" "$tmp/t.S" >"$tmp/log" 2>&1; then
        fail "riscv64-unknown-elf-gcc" "${rv_ver:-?}：用 -march=rv32im -mabi=ilp32 編譯失敗：$(head -n 1 "$tmp/log")"
    elif ! have riscv64-unknown-elf-readelf; then
        fail "riscv64-unknown-elf-gcc" "找不到 riscv64-unknown-elf-readelf，無法確認輸出；安裝：$RV_HINT"
    else
        hdr="$(riscv64-unknown-elf-readelf -h "$tmp/t.elf" 2>&1 || true)"
        if ! grep -qE 'Class:[[:space:]]+ELF32' <<<"$hdr"; then
            fail "riscv64-unknown-elf-gcc" "${rv_ver:-?}：編出的不是 ELF32（$(grep -E 'Class:' <<<"$hdr" | tr -s ' ' || echo 讀不到 Class)）"
        elif ! grep -qE 'Machine:[[:space:]]+RISC-V' <<<"$hdr"; then
            fail "riscv64-unknown-elf-gcc" "${rv_ver:-?}：編出的 Machine 不是 RISC-V"
        elif [[ -z "$rv_ver" ]] || ! version_ge "$rv_ver" "$MIN_RV_GCC"; then
            fail "riscv64-unknown-elf-gcc" "${rv_ver:-?}（需要 >= $MIN_RV_GCC）"
        else
            pass "riscv64-unknown-elf-gcc" "$rv_ver（rv32im/ilp32 → ELF32 RISC-V）"
        fi
    fi
    rm -rf "$tmp"
fi
if have riscv64-unknown-elf-objdump; then
    pass "riscv64-unknown-elf-objdump" "$(riscv64-unknown-elf-objdump --version 2>&1 | head -n 1 | first_version)"
else
    fail "riscv64-unknown-elf-objdump" "找不到；安裝：$RV_HINT"
fi

# --- 參考模擬器 ------------------------------------------------------------
if have spike; then
    # spike --help 的第一行是版本，但結束碼不是 0。
    spike_ver="$(spike --help 2>&1 | head -n 1 || true)"
    pass "spike" "${spike_ver:-（讀不到版本）}"
else
    fail "spike" "找不到；Spike 要從原始碼建置，步驟見 docs/setup.md 的「Spike」一節"
fi
check_version "dtc" dtc "1.4" "sudo apt install device-tree-compiler"
if have qemu-system-riscv32; then
    pass "qemu-system-riscv32" "$(qemu-system-riscv32 --version 2>&1 | head -n 1 | first_version)"
else
    warn "qemu-system-riscv32" "找不到（第二參考，非必要）；安裝：sudo apt install qemu-system-misc"
fi

# --- Python 與 NumPy -------------------------------------------------------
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
fi

echo
echo "FAIL $N_FAIL、WARN $N_WARN"
if [[ "$N_FAIL" -ne 0 ]]; then
    echo "有項目沒過，照上面的提示或 docs/setup.md 補齊後再跑一次。"
    exit 1
fi
exit 0
