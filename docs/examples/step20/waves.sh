#!/usr/bin/env bash
# docs/examples/step20/waves.sh — 錄一段延遲線的波形，再把 FST 檔裡第 0–3 列的輸出印成表格。
# 有桌面環境時直接用 gtkwave 開同一個檔案；這支腳本給只有終端機的人。在 repo 根目錄執行（要先建置過 build/dev）。
set -euo pipefail
rm -rf /tmp/step20/waves
mkdir -p /tmp/step20/waves
BITEXACT_WAVES=/tmp/step20/waves build/dev/test/rtl/bitexact_rtl_tests \
    --gtest_filter='SkewDelay.RowRIsRCyclesLate' --gtest_brief=1 > /dev/null
ls /tmp/step20/waves
# fst2vcd（gtkwave 套件附的）把 FST 轉成文字格式的 VCD：每個訊號一個代號，每次改變一行「b<二進位> <代號>」。
fst2vcd /tmp/step20/waves/skew_delay_RowRIsRCyclesLate.fst | python3 -c '
import re, sys
ids, val, rows, now = {}, {}, {}, 0
scope = []
for line in sys.stdin:
    if line.startswith("$scope"):
        scope.append(line.split()[2])
    elif line.startswith("$upscope"):
        scope.pop()
    elif line.startswith("$var"):
        f = line.split()
        ids.setdefault(f[3], []).append(".".join(scope + [f[4]]))
    elif line.startswith("#"):
        rows[now] = dict(val)
        now = int(line[1:])
    elif m := re.match(r"b([01]+) (\S+)", line):
        val[m.group(2)] = int(m.group(1), 2)
rows[now] = dict(val)
def code(sig, r):
    return next(i for i, names in ids.items() if any(re.search(rf"(^|\.){sig}\[?{r}\]?(\[8:0\])?$", n) for n in names))
def at(t, c):  # 時間 t 的值：最後一次改變
    return rows[max(k for k in rows if k <= t)].get(c, 0)
d = [code("d", r) for r in range(4)]
q = [code("q", r) for r in range(4)]
print("cycle  time   d[0..3]          q[0..3]")
for c in range(6):
    t = 10 + 10 * c  # 第一個週期是重置，之後每 10 個時間單位一個週期
    print(f"{c:5}  {t:4}   " + " ".join(f"{at(t, x):3}" for x in d) + "  " + " ".join(f"{at(t, x):3}" for x in q))
'
