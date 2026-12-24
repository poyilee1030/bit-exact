#!/usr/bin/env bash
# docs/examples/step28/no_checker.sh — 覆蓋率一樣滿，但是沒有人檢查結果：錯誤溜過去。
# 在 /tmp/step28/mut 的副本裡把 SRA 改壞（補 0），量覆蓋率，再分別「只看程式跑完沒有」與「和 Spike 比」。
set -euo pipefail
M=/tmp/step28/mut
rm -rf "$M"; mkdir -p "$M"
cp -r CMakeLists.txt include src test fw models rtl "$M"
python3 - "$M/src/hart.cpp" <<'PY'
import sys
s = open(sys.argv[1], encoding="utf-8").read()
old = "static_cast<uint32_t>(as_signed(a) >> (b & 31))"
if s.count(old) != 1:
    sys.exit("突變沒發生：src/hart.cpp 的寫法變了，要跟著改")
open(sys.argv[1], "w", encoding="utf-8").write(s.replace(old, "a >> (b & 31)"))
PY
cmake -S "$M" -B "$M/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBITEXACT_RTL=OFF > /dev/null
cmake --build "$M/build" --target bitexact > "$M/build.log" 2>&1 || { tail -n 20 "$M/build.log" >&2; exit 2; }
for bx in build/dev/bitexact "$M/build/bitexact"; do
    logs="/tmp/step28/logs$([[ "$bx" == /tmp/* ]] && echo -mut || true)"
    [[ "$bx" == /tmp/* ]] && echo "== SRA 改壞的模擬器" || echo "== 正確的模擬器"
    out="$(scripts/run_random.sh --bitexact "$bx" --count 200 --logs "$logs" --keep /tmp/step28/keep || true)"
    echo "   覆蓋率：$(scripts/isa_coverage.py --set 隨機程式 "$logs"/seed*.log | awk '/^合計/ {print $3}')"
    # 只看「有沒有跑完」：紀錄的最後一條是寫 tohost = 1
    echo "   只看有沒有跑完：$(tail -qn 1 "$logs"/seed*.log | grep -c 'mem 0x[0-9a-f]* 0x00000001$') 支通過"
    echo "   和 Spike 逐條比：$(tail -n 1 <<<"$out" | sed 's/（.*//')"
done
