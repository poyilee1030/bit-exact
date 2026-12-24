#!/usr/bin/env python3
"""scripts/isa_coverage.py — 指令集的功能覆蓋率：規格列出的情況，哪些真的發生過（Step 28）。

用法：scripts/isa_coverage.py --set 名字 <紀錄>… [--set 名字 <紀錄>…] [--bins spec/isa_coverage.toml]
                               [--missing] [--floor spec/coverage_floor.toml]

讀 bitexact run --trace 的逐指令紀錄（格式和 Spike 的 --log-commits 相同），照 spec/isa_coverage.toml 數每一個情況
（bin）發生幾次。每一個 --set 是一欄（例如官方測試、隨機程式），最後一欄把它們合併。
  --missing  逐條列出合併之後還沒發生過的情況
  --floor    和下限比（Step 30）：任何一欄低於下限就是 1

紀錄裡只有「寫進暫存器的值」，沒有來源的值：這裡自己記著 32 個暫存器現在是多少，執行到誰就查誰。
覆蓋率只說「發生過」，不說「結果對」：對不對由 scripts/diff_spike.sh 負責。

結束碼：0 = 算好了（有沒發生過的也是 0）、1 = 紀錄讀不懂或低於下限、2 = 描述檔或用法有錯。
"""
import argparse
import ast
import sys
import tomllib
from collections import Counter
from itertools import product
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import coverage_floor  # noqa: E402
import diff_trace  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
BINS = ROOT / "spec" / "isa_coverage.toml"
MCAUSE = 0x342
MEPC = 0x341


class SpecError(Exception):
    """描述檔寫錯了。"""


# ---------- 解碼：照規格的指令表另外寫一份，不看 src/decode.cpp ----------
R = {(0, 0): "add", (0, 0x20): "sub", (1, 0): "sll", (2, 0): "slt", (3, 0): "sltu", (4, 0): "xor", (5, 0): "srl", (5, 0x20): "sra",
     (6, 0): "or", (7, 0): "and", (0, 1): "mul", (1, 1): "mulh", (2, 1): "mulhsu", (3, 1): "mulhu", (4, 1): "div", (5, 1): "divu",
     (6, 1): "rem", (7, 1): "remu"}
IMM = {0: "addi", 2: "slti", 3: "sltiu", 4: "xori", 6: "ori", 7: "andi"}
LOAD = {0: "lb", 1: "lh", 2: "lw", 4: "lbu", 5: "lhu"}
STORE = {0: "sb", 1: "sh", 2: "sw"}
BRANCH = {0: "beq", 1: "bne", 4: "blt", 5: "bge", 6: "bltu", 7: "bgeu"}
CSR = {1: "csrrw", 2: "csrrs", 3: "csrrc", 5: "csrrwi", 6: "csrrsi", 7: "csrrci"}
FORMAT = {**{n: "R" for n in R.values()}, **{n: "I" for n in [*IMM.values(), "jalr"]}, **{n: "shift" for n in ("slli", "srli", "srai")},
          **{n: "load" for n in LOAD.values()}, **{n: "S" for n in STORE.values()}, **{n: "B" for n in BRANCH.values()},
          "lui": "U", "auipc": "U", "jal": "U", **{n: "csri" if n.endswith("i") else "csr" for n in CSR.values()}, "fence": "none", "fence.i": "none",
          "mret": "none", "wfi": "none", "trap": "trap", "csr": "anycsr"}
# 每一種格式的條件能用哪些名字：寫了這條指令沒有的欄位（例如 addi 的 rs2）要當成錯誤，不能默默算成 0。
A, B = {"rs1", "a", "ua", "d1", "p1"}, {"rs2", "b", "ub", "d2", "p2"}
NAMES = {"R": {"op", "rd"} | A | B, "I": {"op", "rd", "imm"} | A, "shift": {"op", "rd", "shamt"} | A, "load": {"op", "rd", "imm", "addr", "v"} | A,
         "S": {"op", "imm", "addr"} | A | B, "B": {"op", "imm", "taken"} | A | B, "U": {"op", "rd", "imm"}, "csr": {"op", "rd", "csr"} | A,
         "csri": {"op", "rd", "csr", "uimm"},
         "none": {"op"}, "trap": {"op", "mcause"},
         "anycsr": {"op", "rd", "csr", "writes"}}


def signed(v, bits=32):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def decode(i):
    """指令字 → (名字, rd, rs1, rs2, 立即數)。不認得的回傳名字 None（紀錄裡只有執行過的合法指令，不該發生）。"""
    op, rd, f3, rs1, rs2, f7 = i & 0x7F, i >> 7 & 31, i >> 12 & 7, i >> 15 & 31, i >> 20 & 31, i >> 25
    if op == 0x33:
        return R.get((f3, f7)), rd, rs1, rs2, 0
    if op == 0x13:
        if f3 in (1, 5):
            return {(1, 0): "slli", (5, 0): "srli", (5, 0x20): "srai"}.get((f3, f7)), rd, rs1, 0, rs2
        return IMM[f3], rd, rs1, 0, signed(i >> 20, 12)
    if op == 0x03:
        return LOAD.get(f3), rd, rs1, 0, signed(i >> 20, 12)
    if op == 0x23:
        return STORE.get(f3), 0, rs1, rs2, signed(f7 << 5 | rd, 12)
    if op == 0x63:
        return BRANCH.get(f3), 0, rs1, rs2, signed((i >> 31) << 12 | (i >> 7 & 1) << 11 | (i >> 25 & 63) << 5 | (i >> 8 & 15) << 1, 13)
    if op in (0x37, 0x17):
        return "lui" if op == 0x37 else "auipc", rd, 0, 0, signed(i & 0xFFFFF000)
    if op == 0x6F:
        return "jal", rd, 0, 0, signed((i >> 31) << 20 | (i >> 12 & 255) << 12 | (i >> 20 & 1) << 11 | (i >> 21 & 1023) << 1, 21)
    if op == 0x67 and f3 == 0:
        return "jalr", rd, rs1, 0, signed(i >> 20, 12)
    if op == 0x0F and f3 in (0, 1):
        return ("fence", "fence.i")[f3], 0, 0, 0, 0
    if op == 0x73:
        if f3 == 0:
            return {0x30200073: "mret", 0x10500073: "wfi"}.get(i), 0, 0, 0, 0
        return CSR.get(f3), rd, rs1, 0, i >> 20
    return None, 0, 0, 0, 0


# ---------- 描述檔 ----------
class Bin:
    def __init__(self, group, spec, name, op, when, given, skip):
        self.group, self.spec, self.name, self.op, self.skip = group, spec, name, op, skip
        try:
            tree = ast.parse(when, mode="eval")
        except SyntaxError as e:
            raise SpecError(f"{name}：when 看不懂：{when}（{e.msg}）") from None
        bad = {n.id for n in ast.walk(tree) if isinstance(n, ast.Name)} - NAMES[FORMAT[op]] - set(given) - {"int"}
        if bad:
            raise SpecError(f"{name}：{op} 沒有 {'、'.join(sorted(bad))}；能用的是 {'、'.join(sorted(NAMES[FORMAT[op]]))}")

        class Fill(ast.NodeTransformer):  # each 的名字直接換成這個 bin 的值
            def visit_Name(self, node):
                return ast.copy_location(ast.Constant(given[node.id]), node) if node.id in given else node
        self.tree = Fill().visit(tree).body


KEYS = {"group", "spec", "name", "ops", "each", "when", "skip"}


def load_bins(path):
    try:
        doc = tomllib.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, tomllib.TOMLDecodeError) as e:
        raise SpecError(f"{path}：{e}") from None
    bins, seen = [], set()
    for c in doc.get("cover", []):
        what = c.get("name", "（沒有名字的 cover）")
        if set(c) - KEYS or {"group", "spec", "name", "ops", "when"} - set(c):
            raise SpecError(f"{what}：要有 group、spec、name、ops、when；可以有 each、skip；其他的不認得")
        if not c["spec"].strip():
            raise SpecError(f"{what}：spec 是空的，每一條都要有規格的出處")
        each = c.get("each", {})
        for op in c["ops"]:
            if op not in FORMAT:
                raise SpecError(f"{what}：不認得指令 {op}")
            for values in product(*each.values()):
                given = dict(zip(each, values))
                try:
                    name = c["name"].format(op=op, **given)
                except (KeyError, IndexError, ValueError) as e:
                    raise SpecError(f"{what}：名字裡的 {{…}} 只能用 op 和 each 的名字，這一條沒有 {str(e).strip(chr(39))}") from None
                if name in seen:
                    raise SpecError(f"重複的名字：{name}")
                seen.add(name)
                bins.append(Bin(c["group"], c["spec"], name, op, c["when"], given, c.get("skip")))
    if not bins:
        raise SpecError(f"{path}：一條 cover 都沒有")
    return bins


# ---------- 數 ----------
class Counters:
    """一組 bin 編成「每一種指令一個函式」：執行到 add 時，只算 add 的那些條件。"""

    def __init__(self, bins):
        self.bins = bins
        self.by_op = {}
        for op in {b.op for b in bins}:
            index = [i for i, b in enumerate(bins) if b.op == op]
            tree = ast.Expression(ast.Tuple([bins[i].tree for i in index], ast.Load()))
            self.by_op[op] = (index, compile(ast.fix_missing_locations(tree), f"<{op}>", "eval"))

    def count(self, entries):
        """一份紀錄（diff_trace.Entry 的串列）→ Counter：bin 的編號 → 次數。"""
        hits = Counter()
        x = [0] * 32       # 每個暫存器現在的值
        writer = {}        # 暫存器 → (第幾條指令寫的, 那條指令屬於哪一類)
        expected = None    # 不出例外的話，下一條的 PC
        trapped = False    # 剛進過例外，還沒有人讀 mcause

        mepc = None        # mret 會回到哪裡；紀錄從中間開始、還沒看過寫入時不知道

        def hit(op, env):
            if op in self.by_op:
                index, code = self.by_op[op]
                for i, yes in zip(index, self.evaluate(index, code, env)):
                    if yes:
                        hits[i] += 1

        for n, e in enumerate(entries):
            op, rd, rs1, rs2, imm = decode(e.insn)
            if op is None:
                raise diff_trace.TraceError(f"紀錄裡有認不得的指令：{e.line}")
            # 沒有照順序走 = 中間有一條指令出了例外（出例外的指令不退休，紀錄裡沒有它）。
            if expected is not None and e.pc != expected:
                trapped = True
                mepc = expected  # 出例外的就是那一條：硬體把它的位址存進 mepc
            ua, ub = x[rs1], x[rs2]
            a, b = signed(ua), signed(ub)

            def back(r):  # r 是前幾條寫的；太遠（或 x0）回 0
                at, kind = writer.get(r, (-100, ""))
                return (n - at, kind) if n - at <= 9 else (0, "")
            (d1, p1), (d2, p2) = back(rs1), back(rs2)
            taken = {"beq": a == b, "bne": a != b, "blt": a < b, "bge": a >= b, "bltu": ua < ub, "bgeu": ua >= ub}.get(op, False)
            hit(op, {"op": op, "rd": rd, "rs1": rs1, "rs2": rs2, "imm": imm, "shamt": imm, "csr": imm, "uimm": rs1, "a": a, "b": b, "ua": ua, "ub": ub,
                     "d1": d1, "d2": d2, "p1": p1, "p2": p2, "taken": taken, "addr": e.mem[0] if e.mem else None,
                     "v": self.loaded(op, e.regs.get(rd))})
            if op.startswith("csr"):
                hit("csr", {"op": op, "rd": rd, "csr": imm, "writes": op in ("csrrw", "csrrwi") or rs1 != 0})
            if op.startswith("csr") and imm == MCAUSE and trapped and rd:
                hit("trap", {"op": "trap", "mcause": e.regs.get(rd)})
                trapped = False
            if op.startswith("csr") and imm == MEPC:
                src = rs1 if op.endswith("i") else ua
                old = 0 if mepc is None else mepc
                mepc = {"w": src, "s": old | src, "c": old & ~src}[op[4]] & ~3 if mepc is not None or op[4] == "w" else None
            expected = {"jal": e.pc + imm, "jalr": ua + imm & ~1, "mret": mepc}.get(op, e.pc + (imm if taken else 4))
            if expected is not None:
                expected &= 0xFFFFFFFF
            for r, v in e.regs.items():
                if r:
                    x[r] = v
                    writer[r] = (n, "load" if FORMAT[op] == "load" else "muldiv" if op.startswith(("mul", "div", "rem")) else "other")
        return hits

    def evaluate(self, index, code, env):
        """算這種指令的每個條件。算不下去（查表查不到、除以 0…）是描述檔寫錯：說出是哪一條。"""
        scope = {"__builtins__": {}, "int": int}
        try:
            return eval(code, scope, env)
        except Exception:  # noqa: BLE001  條件是描述檔寫的，什麼錯都可能
            for i in index:
                try:
                    eval(compile(ast.fix_missing_locations(ast.Expression(self.bins[i].tree)), "<when>", "eval"), scope, env)
                except Exception as e:  # noqa: BLE001
                    raise SpecError(f"{self.bins[i].name}：when 算不出來（{type(e).__name__}：{e}）") from None
            raise

    @staticmethod
    def loaded(op, value):
        """載入的值（補符號之前）；rd = x0 時紀錄裡沒有值，當成 0。"""
        return 0 if value is None else value & {"lb": 0xFF, "lbu": 0xFF, "lh": 0xFFFF, "lhu": 0xFFFF}.get(op, 0xFFFFFFFF)


# ---------- 報告 ----------
def report(bins, columns, missing):
    """columns：[(名字, Counter)]。"""
    merged = sum((c for _, c in columns), Counter())
    shown = columns + ([("合併", merged)] if len(columns) > 1 else [])
    from unicodedata import east_asian_width as eaw
    pad = lambda s, n: s + " " * (n - sum(2 if eaw(ch) in "WF" else 1 for ch in s))  # noqa: E731
    out = [pad("分組", 14) + pad("情況", 8) + "".join(pad(n, 14) for n, _ in shown)]
    counted = [i for i, b in enumerate(bins) if not b.skip]
    for g in [*dict.fromkeys(b.group for b in bins), "合計"]:
        index = [i for i in counted if g in (bins[i].group, "合計")]
        hit = [sum(c[i] > 0 for i in index) for _, c in shown]
        cells = [f"{h}（{100 * h / len(index):.1f}%）" if index else "-" for h in hit]  # 整組都不算進分母：-
        out.append(pad(g, 14) + pad(str(len(index)), 8) + "".join(pad(c, 14) for c in cells))
    skipped = [b for b in bins if b.skip]
    if skipped:
        out.append(f"另外 {len(skipped)} 個不算進分母：")
        out += [f"  {r}：{'、'.join(b.name for b in skipped if b.skip == r)}" for r in dict.fromkeys(b.skip for b in skipped)]
    left = [i for i in counted if not merged[i]]
    out.append(f"還沒發生過：{len(left)} 個")
    if missing:
        out += [f"  {bins[i].group}｜{bins[i].name}（{bins[i].spec}）" for i in left]
    return "\n".join(line.rstrip() for line in out)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--set", action="append", nargs="+", required=True, metavar="名字 紀錄")
    ap.add_argument("--bins", default=str(BINS))
    ap.add_argument("--missing", action="store_true")
    ap.add_argument("--floor")
    try:
        args = ap.parse_args(argv)
    except SystemExit as e:
        return 2 if e.code else 0
    if any(len(s) < 2 for s in args.set):
        print("無法計算：--set 後面要有名字和至少一份紀錄", file=sys.stderr)
        return 2
    try:
        bins = load_bins(args.bins)
        counters = Counters(bins)
        columns = [(s[0], sum((counters.count(diff_trace.read_trace(p)) for p in s[1:]), Counter())) for s in args.set]
    except SpecError as e:
        print(f"描述檔有錯：{e}", file=sys.stderr)
        return 2
    except diff_trace.TraceError as e:
        print(f"紀錄讀不懂：{e}", file=sys.stderr)
        return 1
    print(report(bins, columns, args.missing))
    if not args.floor:
        return 0
    counted = [i for i, b in enumerate(bins) if not b.skip]
    everything = columns + [("合併", sum((c for _, c in columns), Counter()))]
    try:
        low, lines = coverage_floor.check(args.floor, "isa", {n: sum(c[i] > 0 for i in counted) for n, c in everything})
    except coverage_floor.FloorError as e:
        print(f"下限檔有錯：{e}", file=sys.stderr)
        return 2
    print("\n".join(lines))
    return 1 if low else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
