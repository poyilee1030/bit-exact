#!/usr/bin/env bash
# docs/examples/step27/mutations.sh — 模擬器各改壞一個地方：官方測試抓得到嗎？隨機程式第幾支抓到？
#
# 用法：docs/examples/step27/mutations.sh    （在 repo 根目錄跑；要先建好 build/dev、裝好 Spike）
# 在 /tmp/step27/mut 的副本裡改，repo 本身不動。每種突變跑官方測試與 100 支隨機程式（種子 1–100）。
set -euo pipefail

M=/tmp/step27/mut
rm -rf "$M"; mkdir -p "$M"
cp -r CMakeLists.txt include src test fw models rtl "$M"
cmake -S "$M" -B "$M/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBITEXACT_RTL=OFF > /dev/null

mutate() {
    local what="$1" old="$2" new="$3" out n
    cp src/hart.cpp "$M/src/hart.cpp"
    python3 - "$M/src/hart.cpp" "$old" "$new" <<'PY'
import sys
path, old, new = sys.argv[1:]
s = open(path, encoding="utf-8").read()
if s.count(old) != 1:
    sys.exit(f"突變沒發生：「{old}」出現 {s.count(old)} 次（要剛好 1 次）")
open(path, "w", encoding="utf-8").write(s.replace(old, new))
PY
    cmake --build "$M/build" --target bitexact > "$M/build.log" 2>&1 || { tail -n 20 "$M/build.log" >&2; return 1; }
    echo "== $what"
    out="$(scripts/run_riscv_tests.sh --bitexact "$M/build/bitexact" 2>&1 || true)"
    n="$(grep -cE '^(FAIL|TIMEOUT|ERROR)' <<<"$out" || true)"
    echo "   官方測試：$n 支沒過$(grep -E '^(FAIL|TIMEOUT|ERROR)' <<<"$out" | sed -E 's/^[A-Z]+ +([^：]+)：.*/（\1）/' | tr -d "\n")"
    out="$(scripts/run_random.sh --bitexact "$M/build/bitexact" --count 100 --keep "$M/keep" 2>&1 || true)"
    if grep -q '^DIFF' <<<"$out"; then
        echo "   隨機程式：第 $(sed -nE 's/^DIFF.*（第 ([0-9]+) 支.*/\1/p' <<<"$out") 支就抓到（100 支裡有 $(sed -nE 's/^相同.*不同 ([0-9]+)（.*/\1/p' <<<"$out") 支不同）"
        grep -m1 -A4 '^    不同' <<<"$out" | grep -E '不同|pc|x[0-9]+：|CSR|記憶體' | sed 's/^ */     /'
    else
        echo "   隨機程式：100 支都沒抓到"
    fi
}

mutate "SLTU 當成有號數比" "case Op::SLTU: write_rd(d.rd, a < b ? 1 : 0)" "case Op::SLTU: write_rd(d.rd, as_signed(a) < as_signed(b) ? 1 : 0)"
mutate "MULHSU 的 rs2 當成有號數" "sext64(a) * static_cast<int64_t>(b)" "sext64(a) * sext64(b) + 0"
mutate "SRA 補 0 而不是補符號" "static_cast<uint32_t>(as_signed(a) >> (b & 31))" "a >> (b & 31)"
mutate "沒對齊的載入：報例外之前先動了 rd" "if (addr % size != 0) return raise(cause::kLoadAddrMisaligned, addr);" "if (addr % size != 0) { write_rd(d.rd, 0); return raise(cause::kLoadAddrMisaligned, addr); }"
mutate "SB 的來源暫存器只看編號的低 4 位元（x16 以上會拿錯）" "if (bus_.write(addr, size, b) != MemResult::Ok)" "if (bus_.write(addr, size, d.op == Op::SB ? x_[d.rs2 & 15] : b) != MemResult::Ok)"
mutate "DIV 的有號溢位（最小的負數 ÷ −1）回傳 0" "                write_rd(d.rd, kInt32Min);" "                write_rd(d.rd, 0);"
