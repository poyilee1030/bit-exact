#!/usr/bin/env python3
"""scripts/record_runs.py — 重錄一章引用的實跑輸出（Step 21 起；之前的章各有自己的 record.sh）。

從模板 docs/_src/stepNN.html 讀出每一個 <!--@@run {...}@@-->，在 repo 根目錄照順序執行它的 cmd（bash -o pipefail），
stdout 與 stderr 一起寫進 docs/_src/runs/<file>。所以章裡「貼上執行」的指令就是真的跑過的那一條，不會有兩份。
結束碼要等於 run 裡的 "rc"（沒寫就是 0）；不同時不換掉入庫的輸出，把輸出留在 .tmp。

用法：scripts/record_runs.py step21 [檔名的一部分]     （只重錄檔名含這段字的；要先把 Verilator、Spike 放進 PATH）
結束碼：0 = 全部錄好、1 = 有一條的結束碼和預期不同、2 = 用法錯誤（含：沒有符合的檔名）。
"""
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "docs" / "_src"


def main(argv):
    if not 1 <= len(argv) <= 2 or not (SRC / f"{argv[0]}.html").exists():
        print(__doc__, file=sys.stderr)
        return 2
    only = argv[1] if len(argv) == 2 else ""
    text = (SRC / f"{argv[0]}.html").read_text(encoding="utf-8")
    n = 0
    for raw in re.findall(r"<!--@@run\s+(\{.*?\})@@-->", text, re.S):
        a = json.loads(raw)
        if not a.get("cmd") or only not in a["file"]:
            continue
        r = subprocess.run(["bash", "-o", "pipefail", "-c", a["cmd"]], cwd=ROOT, text=True,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        out = SRC / "runs" / a["file"]
        out.parent.mkdir(parents=True, exist_ok=True)
        if r.returncode != a.get("rc", 0):
            tmp = out.with_suffix(out.suffix + ".tmp")
            tmp.write_text(r.stdout, encoding="utf-8")
            print(f"錄 {a['file']} 失敗：結束碼 {r.returncode}，預期 {a.get('rc', 0)}（輸出留在 {tmp.relative_to(ROOT)}）",
                  file=sys.stderr)
            return 1
        out.write_text(r.stdout, encoding="utf-8")
        print(f"{a['file']}（{len(r.stdout.splitlines())} 行）")
        n += 1
    if n == 0:
        print(f"沒有錄任何一份：{argv[0]} 裡沒有檔名含「{only}」的 @@run", file=sys.stderr)
        return 2
    print(f"錄好 {n} 份")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
