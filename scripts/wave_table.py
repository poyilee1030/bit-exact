#!/usr/bin/env python3
"""scripts/wave_table.py — 把 RTL 測試錄的波形（FST）印成「一個週期一行」的表：沒有桌面環境時代替 GTKWave。

波形是 test/rtl/dut.h 錄的：一個週期 10 個時間單位，上升緣在 +5。每一行是那個週期上升緣「之前」的值，
也就是測試比對時看到的值。用 fst2vcd（gtkwave 套件附的）轉成文字再讀。

用法：scripts/wave_table.py 檔案.fst 訊號... [--from 週期] [--to 週期]
  訊號：名字，或「模組實例.名字」；同名的有好幾個時取最外層的。陣列寫成 q[3]。
    名字後面加 :s 當有號數印；加 :名字0,名字1,… 用名字代替數值（狀態機的狀態）；加 =標題 改欄名。
結束碼：0 = 成功、1 = 找不到訊號或不只一個符合、2 = 用法錯誤、波形讀不了或沒有 fst2vcd。
"""
import argparse
import re
import shutil
import signal
import subprocess
import sys


def read_vcd(path):
    """回傳（{完整名字: (代號, 寬度)}、[(時間, 代號, 二進位字串)]）。"""
    run = subprocess.run(["fst2vcd", path], capture_output=True, text=True)
    text = run.stdout
    if run.returncode != 0 or "$enddefinitions" not in text:
        print(f"{path} 不是讀得了的波形：{(run.stderr or run.stdout).strip()[:200]}", file=sys.stderr)
        sys.exit(2)
    names, changes, scope, now = {}, [], [], 0
    for line in text.split("\n"):
        if line.startswith("$scope"):
            scope.append(line.split()[2])
        elif line.startswith("$upscope"):
            scope.pop()
        elif line.startswith("$var"):
            f = line.split()
            names[".".join(scope + [re.sub(r"\s", "", "".join(f[4:-1]))])] = (f[3], int(f[2]))
        elif line.startswith("#"):
            now = int(line[1:])
        elif m := re.match(r"b([01xz]+) (\S+)", line):
            changes.append((now, m.group(2), m.group(1)))
        elif m := re.match(r"([01xz])(\S+)$", line):
            changes.append((now, m.group(2), m.group(1)))
    return names, changes


def find(names, want):
    """want 要等於訊號名的最後幾段；位元範圍 [8:0] 不用寫。同名的有好幾個時，取層次最淺的（最外層的腳位）。"""
    bare = {re.sub(r"\[\d+:\d+\]$", "", n): v for n, v in names.items()}
    hits = {n: v for n, v in bare.items() if n == want or n.endswith("." + want)}
    shallow = min((n.count(".") for n in hits), default=0)
    hits = {n: v for n, v in hits.items() if n.count(".") == shallow}
    if len({v[0] for v in hits.values()}) != 1:
        print(f"訊號 {want}：" + ("找不到" if not hits else "不只一個：" + "、".join(sorted(hits)[:6])), file=sys.stderr)
        sys.exit(1)
    return next(iter(hits.values()))


def main():
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)  # 接到 head 時安靜結束
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("fst")
    ap.add_argument("signals", nargs="+")
    ap.add_argument("--from", dest="first", type=int, default=0)
    ap.add_argument("--to", dest="last", type=int, default=None)
    a = ap.parse_args()
    if not shutil.which("fst2vcd"):
        print("沒有 fst2vcd：sudo apt install gtkwave", file=sys.stderr)
        return 2
    names, changes = read_vcd(a.fst)
    cols = []
    for s in a.signals:
        s, _, title = s.partition("=")
        name, _, fmt = s.partition(":")
        cols.append((title or name, fmt, *find(names, name)))
    end = max(t for t, _, _ in changes) // 10
    last = end if a.last is None else min(a.last, end)
    values, i, rows = {}, 0, []
    for cycle in range(last + 1):
        while i < len(changes) and changes[i][0] <= cycle * 10:
            values[changes[i][1]] = changes[i][2]
            i += 1
        row = []
        for _, fmt, code, width in cols:
            v = int(values.get(code, "0").replace("x", "0").replace("z", "0"), 2)
            if fmt == "s" and v >> (width - 1):
                v -= 1 << width
            labels = [] if fmt in ("", "s") else fmt.split(",")
            row.append(labels[v] if 0 <= v < len(labels) else str(v))  # 沒給名字的值照印數字
        if cycle >= a.first:
            rows.append([str(cycle)] + row)
    head = ["週期"] + [c[0] for c in cols]
    wide = lambda s: sum(2 if ord(ch) > 0x2E7F else 1 for ch in s)
    w = [max(wide(r[j]) for r in [head] + rows) for j in range(len(head))]
    for r in [head] + rows:
        print("  ".join(" " * (w[j] - wide(r[j])) + r[j] for j in range(len(head))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
