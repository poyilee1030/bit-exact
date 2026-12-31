#!/usr/bin/env bash
# tests/test_check_host_env.sh — scripts/check_host_env.sh 的行為測試。
#
# 不依賴這台機器裝了什麼：每個情境都建一個只含假工具的 PATH，
# 假工具是幾行 shell，印出指定的版本字串。
#
# 結束碼：0 = 全過、1 = 有情境沒過。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SCRIPT="$ROOT/scripts/check_host_env.sh"

# 假 PATH 裡要放的基本工具（腳本本身會用到的 coreutils 等）。
BASIC_TOOLS=(bash sh env cat grep sed awk head tail tr cut mktemp rm mkdir dirname basename uname printf wc readlink ln mv realpath find sort xargs sha256sum)

PASSED=0
FAILED=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# make_tool <dir> <name> <body>：在 dir 裡寫一支可執行的假工具。
make_tool() {
    local dir="$1" name="$2" body="$3"
    printf '#!/bin/sh\n%s\n' "$body" > "$dir/$name"
    chmod +x "$dir/$name"
}

# new_fake_bin：建一個「全部工具都在、版本夠新」的假 PATH，印出目錄。
new_fake_bin() {
    local dir
    dir="$(mktemp -d "$WORK/bin.XXXX")"
    local t real
    for t in "${BASIC_TOOLS[@]}"; do
        real="$(PATH=/usr/bin:/bin type -P "$t" || true)"
        if [[ -n "$real" ]]; then ln -s "$real" "$dir/$t"; fi
    done
    make_tool "$dir" lsb_release 'case "$1" in -rs) echo 24.04;; -ds) echo "Ubuntu 24.04.1 LTS";; *) echo 24.04;; esac'
    make_tool "$dir" gcc         'echo "gcc (Ubuntu 13.3.0-6ubuntu2~24.04) 13.3.0"'
    # g++ -E 用來讀 SystemC 標頭裡的版本。
    make_tool "$dir" g++         'case "$1" in -E) printf "#define SC_VERSION_%s\n" "MAJOR 2" "MINOR 3" "PATCH 4";; *) echo "g++ (Ubuntu 13.3.0-6ubuntu2~24.04) 13.3.0";; esac'
    make_tool "$dir" clang       'echo "Ubuntu clang version 18.1.3 (1ubuntu1)"'
    make_tool "$dir" clang++     'echo "Ubuntu clang version 18.1.3 (1ubuntu1)"'
    make_tool "$dir" cmake       'echo "cmake version 3.28.3"'
    make_tool "$dir" ninja       'echo "1.11.1"'
    make_tool "$dir" git         'echo "git version 2.43.0"'
    make_tool "$dir" pkg-config  'if [ "$1" = "--modversion" ] && [ "$2" = "gtest" ]; then echo 1.14.0; else exit 1; fi'
    make_tool "$dir" dtc         'echo "Version: DTC 1.7.0"'
    make_tool "$dir" python3     'case "$1" in --version) echo "Python 3.12.3";; -c) echo 1.26.4;; esac'
    # 交叉編譯器：真的「產生」一個輸出檔（-o 後面那個參數）。
    make_tool "$dir" riscv64-unknown-elf-gcc '
if [ "$1" = "--version" ]; then echo "riscv64-unknown-elf-gcc () 13.2.0"; exit 0; fi
out=""; prev=""
for a in "$@"; do [ "$prev" = "-o" ] && out="$a"; prev="$a"; done
[ -n "$out" ] && echo fake > "$out"
exit 0'
    make_tool "$dir" riscv64-unknown-elf-readelf '
if [ "$1" = "--version" ]; then echo "GNU readelf (GNU Binutils) 2.42"; exit 0; fi
echo "ELF Header:"
echo "  Class:                             ELF32"
echo "  Machine:                           RISC-V"'
    make_tool "$dir" riscv64-unknown-elf-objdump 'echo "GNU objdump (GNU Binutils) 2.42"'
    make_tool "$dir" riscv64-unknown-elf-objcopy 'echo "GNU objcopy (GNU Binutils) 2.42"'
    make_tool "$dir" riscv64-unknown-elf-nm 'echo "GNU nm (GNU Binutils) 2.42"'
    make_tool "$dir" riscv64-unknown-elf-strip 'echo "GNU strip (GNU Binutils) 2.42"'
    make_tool "$dir" make 'echo "GNU Make 4.3"'
    make_tool "$dir" spike       'echo "Spike RISC-V ISA Simulator 1.1.1-dev" >&2; exit 1'
    make_tool "$dir" qemu-system-riscv32 'echo "QEMU emulator version 8.2.2"'
    make_tool "$dir" verilator   'echo "Verilator 5.054 2026-11-01 rev v5.054"'
    make_tool "$dir" gtkwave     'echo "GTKWave Analyzer v3.3.116 (w)1999-2023 BSI"'
    echo "$dir"
}

# run_case <name> <expected_exit> <bin_dir> [pattern ...]
# pattern 以 "!" 開頭表示「輸出不得包含」。
run_case() {
    local name="$1" want="$2" bin="$3"
    shift 3
    local out rc=0
    out="$(env -i HOME="$WORK" PATH="$bin" "$bin/bash" "$SCRIPT" 2>&1)" || rc=$?
    local ok=1
    if [[ "$rc" != "$want" ]]; then
        echo "  結束碼 $rc，期待 $want"
        ok=0
    fi
    local p
    for p in "$@"; do
        if [[ "$p" == !* ]]; then
            if grep -qE -- "${p:1}" <<<"$out"; then echo "  輸出不應包含：${p:1}"; ok=0; fi
        else
            if ! grep -qE -- "$p" <<<"$out"; then echo "  輸出缺少：$p"; ok=0; fi
        fi
    done
    if [[ "$ok" == 1 ]]; then
        echo "PASS  $name"
        PASSED=$((PASSED + 1))
    else
        echo "FAIL  $name"
        sed 's/^/    | /' <<<"$out"
        FAILED=$((FAILED + 1))
    fi
}

# 1. 全部工具都在、版本夠新 → 0
bin="$(new_fake_bin)"
run_case "全部工具都在 → 結束碼 0" 0 "$bin" \
    "PASS +gcc +13\.3\.0" "PASS +riscv64-unknown-elf-gcc" "PASS +spike" "!^FAIL  "

# 2. 少了 riscv64-unknown-elf-gcc → FAIL、1、說怎麼裝
bin="$(new_fake_bin)"
rm "$bin/riscv64-unknown-elf-gcc"
run_case "少了交叉編譯器 → FAIL、結束碼 1" 1 "$bin" \
    "FAIL +riscv64-unknown-elf-gcc" "apt install .*gcc-riscv64-unknown-elf"

# 3. 交叉編譯器在、但編不出 ELF32 → FAIL
bin="$(new_fake_bin)"
make_tool "$bin" riscv64-unknown-elf-readelf '
echo "  Class:                             ELF64"
echo "  Machine:                           RISC-V"'
run_case "交叉編譯器編不出 ELF32 → FAIL" 1 "$bin" \
    "FAIL +riscv64-unknown-elf-gcc.*ELF32"

# 3b. 交叉編譯器在、但編譯失敗 → FAIL（不是只看指令存在）
bin="$(new_fake_bin)"
make_tool "$bin" riscv64-unknown-elf-gcc 'if [ "$1" = "--version" ]; then echo "riscv64-unknown-elf-gcc () 13.2.0"; exit 0; fi; echo "error: unsupported" >&2; exit 1'
run_case "交叉編譯器編譯失敗 → FAIL" 1 "$bin" \
    "FAIL +riscv64-unknown-elf-gcc"

# 4. Spike 不在 → FAIL，指向 docs/setup.md
bin="$(new_fake_bin)"
rm "$bin/spike"
run_case "Spike 不在 → FAIL、指向 setup.md" 1 "$bin" \
    "FAIL +spike" "docs/setup\.md"

# 4b. 帶著自己裝置的 QEMU（Step 43）：沒建只是 WARN（core 那一組用不到）；建了要是現在的原始碼
QEMU_HOME="$WORK/.local/qemu"
bin="$(new_fake_bin)"
run_case "沒有自己建的 QEMU → WARN、結束碼 0" 0 "$bin" "WARN +qemu-bitexact.*scripts/build_qemu.sh"
mkdir -p "$QEMU_HOME/bin"
make_tool "$QEMU_HOME/bin" qemu-system-riscv32 'echo "QEMU emulator version 11.2.0"'
"$ROOT/scripts/build_qemu.sh" --stamp > "$QEMU_HOME/.qemu-stamp"
run_case "QEMU 是現在的原始碼建的 → PASS" 0 "$bin" "PASS +qemu-bitexact +11\.2\.0"
echo "old stamp" > "$QEMU_HOME/.qemu-stamp"
run_case "qemu/ 改過、QEMU 沒重建 → WARN" 0 "$bin" "WARN +qemu-bitexact.*重跑 scripts/build_qemu.sh"

run_case "沒有自己建的核心 → 兩份各一個 WARN" 0 "$bin" "WARN +riscv-linux .*build_linux.sh（" "WARN +riscv-linux-debug .*build_linux.sh --debug（"
for d in "" -debug; do
    mkdir -p "$WORK/.local/riscv-linux$d"; touch "$WORK/.local/riscv-linux$d/Image"
    "$ROOT/scripts/build_linux.sh" ${d:+--debug} --stamp > "$WORK/.local/riscv-linux$d/.linux-stamp"
done
run_case "兩份核心都是現在的設定建的 → PASS" 0 "$bin" "PASS +riscv-linux " "PASS +riscv-linux-debug "
cp "$WORK/.local/riscv-linux/.linux-stamp" "$WORK/.local/riscv-linux-debug/.linux-stamp"
run_case "裝到另一份的位置 → WARN" 0 "$bin" "WARN +riscv-linux-debug.*重跑 scripts/build_linux.sh --debug"
rm -r "$QEMU_HOME"

# 5. 版本太舊 → FAIL，印出實際版本
bin="$(new_fake_bin)"
make_tool "$bin" cmake 'echo "cmake version 3.10.2"'
run_case "CMake 太舊 → FAIL、印出實際版本" 1 "$bin" \
    "FAIL +cmake +3\.10\.2"

# 6. GoogleTest 不在 → FAIL
bin="$(new_fake_bin)"
make_tool "$bin" pkg-config 'exit 1'
run_case "GoogleTest 不在 → FAIL" 1 "$bin" \
    "FAIL +gtest" "libgtest-dev"

# 6b. SystemC 不在（標頭讀不到）→ FAIL
bin="$(new_fake_bin)"
make_tool "$bin" g++ 'case "$1" in -E) exit 1;; *) echo "g++ (Ubuntu 13.3.0-6ubuntu2~24.04) 13.3.0";; esac'
run_case "SystemC 不在 → FAIL" 1 "$bin" \
    "FAIL +systemc" "libsystemc-dev"

# 7. QEMU 不在 → 只是 WARN，結束碼仍為 0（第二參考，非必要）
bin="$(new_fake_bin)"
rm "$bin/qemu-system-riscv32"
run_case "QEMU 不在 → WARN、結束碼 0" 0 "$bin" \
    "WARN +qemu-system-riscv32" "!^FAIL  "

# 8. 不是 Ubuntu 24.04 → WARN
bin="$(new_fake_bin)"
make_tool "$bin" lsb_release 'case "$1" in -rs) echo 22.04;; *) echo "Ubuntu 22.04.4 LTS";; esac'
run_case "Ubuntu 版本不同 → WARN" 0 "$bin" "WARN +os"

# 9. NumPy 不在 → FAIL
bin="$(new_fake_bin)"
make_tool "$bin" python3 'case "$1" in --version) echo "Python 3.12.3";; -c) echo "ModuleNotFoundError: No module named numpy" >&2; exit 1;; esac'
run_case "NumPy 不在 → FAIL" 1 "$bin" "FAIL +numpy"

# 9-1. Python 3.10 → FAIL（暫存器產生器用 3.11 才有的 tomllib，Step 14）
bin="$(new_fake_bin)"
make_tool "$bin" python3 'case "$1" in --version) echo "Python 3.10.12";; -c) echo 1.26.4;; esac'
run_case "Python 3.10 → FAIL（要 3.11）" 1 "$bin" "FAIL +python3" "3.11"

# 9a. scikit-learn 不在 → 只是 WARN（只有重新產生入庫的模型與測試影像要用，Step 13），結束碼仍為 0
bin="$(new_fake_bin)"
make_tool "$bin" python3 'case "$1" in --version) echo "Python 3.12.3";;
  -c) case "$2" in *sklearn*) echo "ModuleNotFoundError: No module named sklearn" >&2; exit 1;; *) echo 1.26.4;; esac;; esac'
run_case "scikit-learn 不在 → WARN、結束碼 0" 0 "$bin" "WARN +scikit-learn" "python3-sklearn" "PASS +numpy" "!^FAIL  "

# 9b. clang 缺 sanitizer runtime（libclang-rt）→ FAIL，說怎麼裝
bin="$(new_fake_bin)"
make_tool "$bin" clang++ '
case "$*" in *-fsanitize*) echo "ld: cannot find libclang_rt.asan-x86_64.a" >&2; exit 1;; esac
echo "Ubuntu clang version 18.1.3 (1ubuntu1)"'
run_case "clang 連不到 sanitizer runtime → FAIL" 1 "$bin" \
    "FAIL +sanitizer-clang" "libclang-rt"
# 9c. 某個工具的 --version 本身失敗（例如壞掉的 pyenv shim）→ 那一項 FAIL、照樣跑完、結束碼 1
bin="$(new_fake_bin)"
make_tool "$bin" python3 'echo "pyenv: python3: version not installed" >&2; exit 127'
run_case "版本指令失敗 → FAIL 但跑完全部" 1 "$bin" \
    "FAIL +python3" "^FAIL [0-9]+、WARN"

# 9d. spike 不是 build_spike.sh 建的釘住版本（旁邊沒有 .spike-commit）→ WARN
bin="$(new_fake_bin)"
run_case "spike 沒有釘版本紀錄 → WARN" 0 "$bin" "WARN +spike-commit"

# 9e. spike 旁邊的 .spike-commit 和釘的版本一樣 → PASS
bin="$(new_fake_bin)"
pin="$(grep -oE 'SPIKE_COMMIT="[0-9a-f]+"' "$ROOT/scripts/build_spike.sh" | cut -d'"' -f2)"
mkdir -p "$bin/sp/bin"; mv "$bin/spike" "$bin/sp/bin/spike"; ln -s "$bin/sp/bin/spike" "$bin/spike"
echo "$pin" > "$bin/sp/.spike-commit"
run_case "spike 是釘住的 commit → PASS" 0 "$bin" "PASS +spike-commit"

# 9f. objdump 讀不出版本 → FAIL
bin="$(new_fake_bin)"
make_tool "$bin" riscv64-unknown-elf-objdump 'echo "weird output"'
run_case "objdump 讀不出版本 → FAIL" 1 "$bin" "FAIL +riscv64-unknown-elf-objdump"

# 9g. objcopy 不在 → FAIL（Step 4 的組語測試要用它）
bin="$(new_fake_bin)"
rm "$bin/riscv64-unknown-elf-objcopy"
run_case "objcopy 不在 → FAIL" 1 "$bin" "FAIL +riscv64-unknown-elf-objcopy"

# 9h. make 太舊 → FAIL（Step 6 用它建 riscv-tests）
bin="$(new_fake_bin)"
make_tool "$bin" make 'echo "GNU Make 3.81"'
run_case "make 太舊 → FAIL" 1 "$bin" "FAIL +make"

# 11. Verilator（Step 20）不在 → FAIL，指向自己的建置腳本
bin="$(new_fake_bin)"
rm "$bin/verilator"
run_case "Verilator 不在 → FAIL、說怎麼建" 1 "$bin" "FAIL +verilator " "scripts/build_verilator\.sh"

# 11a. apt 的 5.020 太舊（沒有 covergroup）→ FAIL，印出實際版本；不能叫人去 apt 裝
bin="$(new_fake_bin)"
make_tool "$bin" verilator 'echo "Verilator 5.020 2024-01-01 rev (Debian 5.020-1)"'
run_case "Verilator 太舊 → FAIL、印出實際版本" 1 "$bin" "FAIL +verilator +5\.020" "scripts/build_verilator\.sh" "!apt install verilator"

# 11b. 不是 build_verilator.sh 建的（旁邊沒有 .verilator-commit）→ WARN
bin="$(new_fake_bin)"
run_case "verilator 沒有釘版本紀錄 → WARN" 0 "$bin" "PASS +verilator +5\.054" "WARN +verilator-commit"

# 11c. 旁邊的 .verilator-commit 和釘的版本一樣 → PASS；不一樣 → WARN
bin="$(new_fake_bin)"
pin="$(grep -oE 'VERILATOR_COMMIT="[0-9a-f]+"' "$ROOT/scripts/build_verilator.sh" | cut -d'"' -f2)"
mkdir -p "$bin/vl/bin"; mv "$bin/verilator" "$bin/vl/bin/verilator"; ln -s "$bin/vl/bin/verilator" "$bin/verilator"
echo "$pin" > "$bin/vl/.verilator-commit"
run_case "verilator 是釘住的 commit → PASS" 0 "$bin" "PASS +verilator-commit"
echo "0000000000" > "$bin/vl/.verilator-commit"
run_case "verilator 是別的 commit → WARN" 0 "$bin" "WARN +verilator-commit.*重跑 scripts/build_verilator\.sh"

# 11d. GTKWave 不在 → 只是 WARN（只有看波形時要用）
bin="$(new_fake_bin)"
rm "$bin/gtkwave"
run_case "GTKWave 不在 → WARN、結束碼 0" 0 "$bin" "WARN +gtkwave" "!^FAIL  "

# 10. 用法錯誤 → 2
out_rc=0
bash "$SCRIPT" --no-such-flag >/dev/null 2>&1 || out_rc=$?
if [[ "$out_rc" == 2 ]]; then
    echo "PASS  未知參數 → 結束碼 2"; PASSED=$((PASSED + 1))
else
    echo "FAIL  未知參數 → 結束碼 $out_rc，期待 2"; FAILED=$((FAILED + 1))
fi

echo
echo "通過 $PASSED、失敗 $FAILED"
if [[ "$FAILED" -ne 0 ]]; then exit 1; fi
exit 0
