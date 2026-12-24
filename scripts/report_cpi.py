#!/usr/bin/env python3
"""scripts/report_cpi.py — 每支程式的 CPI 拆成幾塊，比較三種分支預測（Step 34）。

用法：scripts/report_cpi.py --bitexact <路徑> [--no-forwarding] <ELF>…

跑 bitexact run --cpu-model=pipeline，讀它印的兩行。每一塊 = 那種停頓的週期 ÷ 退休的指令：
    CPI = 1（每條至少一個週期）+ 資料 + 控制 + 排空 + 多週期 + 開頭（填滿管線的 4 個週期）
加起來一定等於總週期 ÷ 指令數；不等就是模型漏記了，當成錯誤。

結束碼：0 = 印好了、1 = 加起來不等於總週期、2 = 程式跑不起來或輸出讀不懂。
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

PREDICTORS = (("none", "不預測"), ("bht", "BHT"), ("btb", "BHT+BTB"))
PIPELINE = re.compile(r"^PIPELINE 週期 (\d+) = 退休 (\d+) \+ 4 \+ 資料 (\d+) \+ 控制 (\d+) \+ 排空 (\d+) \+ 多週期 (\d+)，", re.M)
PREDICT = re.compile(r"^PREDICT  跳躍 (\d+)：猜錯 (\d+)、方向對但目標晚一級 (\d+)$", re.M)


class Bad(Exception):
    pass


def parse(text):
    """程式印的字 → (週期, 退休, [資料, 控制, 排空, 多週期], 跳躍, 猜錯)。"""
    a, b = PIPELINE.search(text), PREDICT.search(text)
    if not a or not b:
        raise Bad(f"讀不懂輸出：{text.strip()[-200:]}")
    cycles, retired, *stalls = map(int, a.groups())
    if not retired:
        raise Bad("一條指令都沒有退休")
    return cycles, retired, stalls, int(b[1]), int(b[2])


def width(s):
    return sum(1 if ord(c) < 0x1100 else 2 for c in s)


def pad(s, n):
    return s + " " * (n - width(s))


def table(name, results):
    """results：[(預測器的名字, parse() 的結果)]。回傳 (每一行, 加不起來的)。"""
    head = f"{pad(name, 12)}{pad('預測', 10)}  CPI   = 1 +  資料   控制   排空   多週期  開頭    猜對"
    lines, wrong = [head], []
    for label, (cycles, retired, stalls, jumps, miss) in results:
        if retired + 4 + sum(stalls) != cycles:
            wrong.append(f"{name}（{label}）：{retired} + 4 + {'+'.join(map(str, stalls))} 不等於 {cycles}")
        parts = "  ".join(f"{s / retired:.3f}" for s in stalls)
        hit = f"{100 * (jumps - miss) / jumps:5.1f}%" if jumps else "（沒有跳躍）"
        lines.append(f"{'':12}{pad(label, 10)}{cycles / retired:6.3f}       {parts}   {4 / retired:.3f}  {hit}")
    return lines, wrong


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--bitexact", required=True)
    ap.add_argument("--no-forwarding", action="store_true")
    ap.add_argument("elf", nargs="+")
    args = ap.parse_args(argv)
    bad = []
    try:
        for elf in args.elf:
            results = []
            for kind, label in PREDICTORS:
                cmd = [args.bitexact, "run", elf, "--max-insns", "100000000", "--cpu-model=pipeline", f"--branch-predictor={kind}"]
                r = subprocess.run(cmd + ["--no-forwarding"] * args.no_forwarding, capture_output=True, text=True, errors="replace")
                if r.returncode:
                    raise Bad(f"{elf} 沒有通過（結束碼 {r.returncode}）：{r.stderr.strip()[-200:]}")
                results.append((label, parse(r.stderr)))
            lines, wrong = table(Path(elf).stem, results)
            print("\n".join(lines))
            bad += wrong
    except (Bad, OSError) as e:
        print(f"無法統計：{e}", file=sys.stderr)
        return 2
    print("\n".join(bad) if bad else "每一列加起來都等於總週期 ÷ 指令數")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
