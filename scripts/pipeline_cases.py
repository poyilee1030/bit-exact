#!/usr/bin/env python3
"""scripts/pipeline_cases.py — 五級管線的手畫例子：檢查、畫圖、放進規格（Step 31）。

用法：scripts/pipeline_cases.py            檢查 test/vectors/pipeline_cases.txt，印出每一張圖
      scripts/pipeline_cases.py --write    同時把圖寫進 docs/cpu-timing-spec.md 的標記之間

檢查三件事：指令字和組合語言相同（用 GNU 組譯器）；規格第 5 節的公式算出的每一級、總週期、停頓的原因，和手畫的相同；
規格裡的圖和例子檔相同。公式只有一條遞迴，不走週期：和 Step 32 逐週期的 C++ 模型是兩種做法。

結束碼：0 = 全部相同、1 = 有不同、2 = 檔案讀不懂或沒有組譯器。
"""
import argparse
import re
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts" / "golden"))
from pipeline import CAUSES, PREDICTORS, Formula, fields  # noqa: E402

CASES = ROOT / "test" / "vectors" / "pipeline_cases.txt"
SPEC = ROOT / "docs" / "cpu-timing-spec.md"
STAGES = ("IF", "ID", "EX", "MEM", "WB")
TOTAL = re.compile(r"^total (\d+) = (\d+) \+ 4" + "".join(rf" \+ {c} (\d+)" for c in CAUSES) + "$")


class Bad(Exception):
    pass


@dataclass
class Row:
    pc: int
    insn: int
    at: tuple  # 第一次進到 IF、ID、EX、MEM、WB 的週期
    asm: str
    trap: bool = False


@dataclass
class Case:
    name: str
    note: str = ""
    forwarding: str = "on"  # on、off、any（開不開都一樣：兩種都檢查）
    mul: int = 3
    div: int = 34
    predictor: str = "none"
    rows: list = field(default_factory=list)
    total: int = 0
    retired: int = 0
    causes: dict = field(default_factory=dict)


def load(path=CASES):
    cases = []
    for n, line in enumerate(Path(path).read_text(encoding="utf-8").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        word, _, rest = line.partition(" ")
        try:
            if word == "case":
                name, *options = rest.split()
                c = Case(name)
                for o in options:
                    k, v = o.split("=")
                    if k == "forwarding" and v in ("on", "off", "any"):
                        c.forwarding = v
                    elif k == "predictor" and v in PREDICTORS:
                        c.predictor = v
                    elif k in ("mul", "div"):
                        setattr(c, k, int(v))
                    else:
                        raise ValueError(o)
                cases.append(c)
            elif word == "note":
                cases[-1].note = rest
            elif word == "total":
                m = TOTAL.match(line)
                c = cases[-1]
                c.total, c.retired, *causes = map(int, m.groups())
                c.causes = dict(zip(CAUSES, causes))
            else:
                trap = word == "trap"
                pc, insn, *at = (rest if trap else line).split(maxsplit=7)
                cases[-1].rows.append(Row(int(pc, 16), int(insn, 16), tuple(map(int, at[:5])), at[5], trap))
        except (ValueError, AttributeError, IndexError) as e:
            raise Bad(f"{path}:{n}：看不懂：{line}（{e}）") from None
    if not cases or not all(c.rows and c.total for c in cases):
        raise Bad(f"{path}：每個例子都要有指令與 total")
    return cases


# ---------- 規格第 5 節的公式（scripts/golden/pipeline.py） ----------
def formula(case, forwarding):
    """回傳 (每條的五個週期, 總週期, 退休幾條, 各種原因)。"""
    f = Formula(forwarding, case.mul, case.div, case.predictor)
    times = list(f.times((r.pc, r.insn, r.trap) for r in case.rows))
    return times, f.total, f.retired, f.causes


# ---------- 畫圖 ----------
def draw(case):
    """一張管線圖：一列一條指令、一欄一個週期；停著的時候重複那一級的名字。"""
    asm_w = max(len(r.asm) for r in case.rows) + 2
    lines = [" " * asm_w + "".join(f"{c:<5}" for c in range(1, case.total + 1)).rstrip()]
    for r in case.rows:
        cells = []
        for c in range(1, case.total + 1):
            inside = [s for s, a, b in zip(STAGES, r.at, (*r.at[1:], r.at[4] + 1)) if a <= c < b]
            cells.append(f"{inside[0] if inside else '':<5}")
        lines.append((r.asm.ljust(asm_w) + "".join(cells)).rstrip())
    parts = " + ".join(f"{n} {case.causes[c]}" for c, n in zip(CAUSES, ("資料", "控制", "排空", "多週期")) if case.causes[c])
    lines.append(f"總週期 {case.total} = {case.retired} + 4" + (f" + {parts}" if parts else ""))
    return "\n".join(lines)


def options(case):
    text = {"on": "有 forwarding", "off": "沒有 forwarding", "any": "有沒有 forwarding 都一樣"}[case.forwarding]
    text += {"none": "", "bht": "、BHT", "btb": "、BHT 加 BTB"}[case.predictor]
    kinds = {fields(r.insn)[2] for r in case.rows if not r.trap}
    return text + "".join(f"、{n} {getattr(case, k)} 個週期" for k, n in (("mul", "乘法"), ("div", "除法")) if k in kinds)


def section(cases):
    out = []
    for i, c in enumerate(cases, 1):
        out.append(f"**例子 {i}　`{c.name}`**（{options(c)}）：{c.note}。\n\n```text\n{draw(c)}\n```\n")
    return "\n".join(out)


# ---------- 檢查 ----------
def assemble(rows):
    """GNU 組譯器對同樣的組合語言給出的指令字。絕對位址的目標靠 .org 對齊。"""
    with tempfile.TemporaryDirectory() as d:
        src = "".join(f".org {r.pc - 0x80000000:#x}\n{re.sub(r'0x8([0-9a-f]{7})$', lambda m: '_start + ' + str(int(m[1], 16)), r.asm)}\n" for r in sorted({r.pc: r for r in rows}.values(), key=lambda r: r.pc))  # 迴圈裡同一條會出現好幾次
        (Path(d) / "a.s").write_text(".option norelax\n.globl _start\n_start:\n" + src)
        cmds = (["riscv64-unknown-elf-as", "-march=rv32im_zicsr_zifencei", "-mabi=ilp32", "-o", f"{d}/a.o", f"{d}/a.s"],
                ["riscv64-unknown-elf-ld", "-melf32lriscv", "-Ttext=0x80000000", "-o", f"{d}/a.elf", f"{d}/a.o"],
                ["riscv64-unknown-elf-objcopy", "-O", "binary", "-j", ".text", f"{d}/a.elf", f"{d}/a.bin"])
        for c in cmds:
            try:
                r = subprocess.run(c, capture_output=True, text=True)
            except FileNotFoundError:
                raise Bad(f"找不到 {c[0]}（照 docs/setup.md 安裝）") from None
            if r.returncode:
                raise Bad(f"{c[0]}：{r.stderr.strip()[:300]}")
        code = (Path(d) / "a.bin").read_bytes()
        return [int.from_bytes(code[r.pc - 0x80000000:][:4], "little") for r in rows]


def check(case):
    """回傳不同的地方。"""
    out = []
    for r, want in zip(case.rows, assemble(case.rows)):
        if r.insn != want:
            out.append(f"{r.asm}：指令字寫 {r.insn:08x}，組譯器說 {want:08x}")
    for forwarding in {"on": (True,), "off": (False,), "any": (True, False)}[case.forwarding]:
        at, total, retired, causes = formula(case, forwarding)
        for r, got in zip(case.rows, at):
            if r.at != got:
                out.append(f"{r.asm}：手畫的是 {r.at}，公式算的是 {got}")
        if (total, retired, causes) != (case.total, case.retired, case.causes):
            out.append(f"總週期、退休、原因：手寫 {case.total}、{case.retired}、{case.causes}，公式 {total}、{retired}、{causes}")
    if case.total != case.retired + 4 + sum(case.causes.values()):
        out.append("total 那一行加不起來")
    return [f"{case.name}：{o}" for o in out]


MARK = re.compile(r"(<!-- PIPELINE_CASES_START -->\n)(.*?)(<!-- PIPELINE_CASES_END -->)", re.S)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--cases", default=str(CASES))
    ap.add_argument("--spec", default=str(SPEC))
    args = ap.parse_args(argv)
    try:
        cases = load(args.cases)
        wrong = [w for c in cases for w in check(c)]
        text = Path(args.spec).read_text(encoding="utf-8")
        m = MARK.search(text)
        if not m:
            raise Bad(f"{args.spec}：找不到 PIPELINE_CASES 的標記")
        want = section(cases)
        if args.write and not wrong:
            Path(args.spec).write_text(text[:m.start(2)] + "\n" + want + "\n" + text[m.end(2):], encoding="utf-8")
        elif args.write:
            wrong.append(f"{Path(args.spec).name} 沒有改：先把例子檔改對，再跑一次 --write")
        elif m[2].strip() != want.strip():
            wrong.append(f"{Path(args.spec).name} 裡的圖和例子檔不同：跑 scripts/pipeline_cases.py --write")
    except (Bad, OSError, UnicodeDecodeError) as e:
        print(f"無法檢查：{e}", file=sys.stderr)
        return 2
    for c in cases:
        print(f"\n== {c.name}（{options(c)}）\n{draw(c)}")
    print(f"\n{len(cases)} 個例子，{'全部和公式相同' if not wrong else '有不同：'}")
    print("\n".join(wrong))
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
