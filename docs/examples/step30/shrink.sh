#!/usr/bin/env bash
# docs/examples/step30/shrink.sh — 模擬器各改壞一個地方，隨機程式抓到之後自動縮短。
#
# 用法：docs/examples/step30/shrink.sh [存放目錄]   （在 repo 根目錄跑；要先裝好 Spike）
# 在 /tmp/step30/isa 的副本裡改，repo 本身不動。縮短後的程式放進存放目錄（預設 /tmp/step30/small）。
set -euo pipefail

M=/tmp/step30/isa; OUT="${1:-/tmp/step30/small}"
rm -rf "$M"; mkdir -p "$M" "$OUT"
cp -r CMakeLists.txt include src test fw models rtl "$M"
cmake -S "$M" -B "$M/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBITEXACT_RTL=OFF > /dev/null

shrink() {  # shrink <說明> <檔名> <原文> <改成>
    local out seed
    cp src/hart.cpp "$M/src/hart.cpp"
    python3 - "$M/src/hart.cpp" "$3" "$4" <<'PY'
import sys
path, old, new = sys.argv[1:]
s = open(path, encoding="utf-8").read()
if s.count(old) != 1:
    sys.exit(f"突變沒發生：「{old}」出現 {s.count(old)} 次（要剛好 1 次）")
open(path, "w", encoding="utf-8").write(s.replace(old, new))
PY
    cmake --build "$M/build" --target bitexact > "$M/build.log" 2>&1 || { tail -n 20 "$M/build.log" >&2; return 1; }
    out="$(scripts/run_random.sh --bitexact "$M/build/bitexact" --count 40 --keep "$M/keep" 2>&1 || true)"
    seed="$(sed -nE 's/^DIFF +種子 ([0-9]+).*/\1/p' <<<"$out")"
    [[ -n "$seed" ]] || { echo "沒抓到：$1" >&2; return 1; }
    echo "== $1：種子 $seed"
    python3 scripts/shrink.py "$M/keep/seed$seed.S" --bitexact "$M/build/bitexact" -o "$OUT/$2.S" | sed -n 1p
    sed -n '/RANDOM_BEGIN/,/RANDOM_END/p' "$OUT/$2.S" | sed '1d;$d'
}
shrink "SRA 補 0 而不是補符號" sra_sign "static_cast<uint32_t>(as_signed(a) >> (b & 31))" "a >> (b & 31)"
shrink "SB 的來源暫存器只看編號的低 4 位元" sb_high_register "if (bus_.write(addr, size, b) != MemResult::Ok)" \
    "if (bus_.write(addr, size, d.op == Op::SB ? x_[d.rs2 & 15] : b) != MemResult::Ok)"
shrink "DIV 的溢位（最小的負數 ÷ −1）回傳 0" div_overflow "                write_rd(d.rd, kInt32Min);" "                write_rd(d.rd, 0);"
