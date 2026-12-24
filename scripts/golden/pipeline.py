#!/usr/bin/env python3
"""scripts/golden/pipeline.py — 五級管線的總週期，用公式算（docs/cpu-timing-spec.md 第 5 節）。

用法：scripts/golden/pipeline.py --trace FILE [--forwarding on|off] [--mul N] [--div N] [--predictor none|bht|btb]

讀 bitexact run --trace 的逐指令紀錄，印週期數、停頓的原因與猜錯幾次，格式和 bitexact run --cpu-model=pipeline 相同。
做法和 C++ 的模型（src/pipeline.cpp）不同：那邊一個週期一個週期推五格，這裡每條指令只算一次「最早能在哪個週期進 EX」。

紀錄裡只有退休的指令。發生例外與進中斷的地方，用「下一條應該在哪裡」找出來：這裡自己追暫存器的值，
算出每一條之後的 PC，和紀錄的下一條不同，中間就是進了一次 trap（它佔管線的一格）。
所以有三種 trap 找不到：第一條指令就發生的、最後一條退休之後才發生的、處理程式的第一條自己又發生的（紀錄裡都沒有痕跡）。
正常結束的程式（寫 tohost 停下來）不會有後兩種；C++ 的模型都會算進去，所以碰到時兩邊的數字會不同。

結束碼：0 = 算完、2 = 讀不懂紀錄或用法錯誤。
"""
import argparse
import re
import sys

CAUSES = ("data", "control", "drain", "multi")
M32 = 0xFFFFFFFF


class TraceError(Exception):
    pass


# ---------- 規格第 3 節的表 ----------
def fields(insn):
    """讀哪些暫存器、寫哪個、屬於哪一類。"""
    op, rd, f3, rs1, rs2, f7 = insn & 0x7F, insn >> 7 & 31, insn >> 12 & 7, insn >> 15 & 31, insn >> 20 & 31, insn >> 25
    if op == 0x33:
        return (rs1, rs2), rd, ("div" if f3 >= 4 else "mul") if f7 == 1 else "alu"
    if op == 0x03:
        return (rs1,), rd, "load"
    if op == 0x23:
        return (rs1, rs2), 0, "store"
    if op == 0x63:
        return (rs1, rs2), 0, "jump"
    if op == 0x67:
        return (rs1,), rd, "jump"
    if op == 0x6F:
        return (), rd, "jump"
    if op == 0x13:
        return (rs1,), rd, "alu"
    if op in (0x37, 0x17):
        return (), rd, "alu"
    if op == 0x0F and f3 == 0:
        return (), 0, "alu"
    return (), 0, "drain"  # CSR、mret、wfi、fence.i：等前面全部寫回，來源一定拿得到


def sext(v, bits):
    return (v & ((1 << bits) - 1)) - ((v >> (bits - 1) & 1) << bits)


def direct_target(pc, insn):
    """分支與 jal：pc + 立即數。"""
    if insn & 0x7F == 0x6F:
        imm = sext((insn >> 31) << 20 | (insn >> 12 & 0xFF) << 12 | (insn >> 20 & 1) << 11 | (insn >> 21 & 0x3FF) << 1, 21)
    else:
        imm = sext((insn >> 31) << 12 | (insn >> 7 & 1) << 11 | (insn >> 25 & 0x3F) << 5 | (insn >> 8 & 0xF) << 1, 13)
    return pc + imm & M32


# ---------- 規格 4.6：分支預測 ----------
PREDICTORS = ("none", "bht", "btb")


class Predictor:
    """guess() 回傳 (IF 接著抓哪裡, 到 ID 之後改抓哪裡)。表用字典存，沒出現過的就是初值。"""

    def __init__(self, kind):
        self.kind, self.count, self.target = kind, {}, {}

    def guess(self, pc, insn):
        op, fall = insn & 0x7F, pc + 4 & M32
        likely = op != 0x63 or self.count.get(pc >> 2 & 0xFF, 1) > 1
        if self.kind == "bht" and op != 0x67 and likely:
            return fall, direct_target(pc, insn)
        if self.kind == "btb" and likely:
            seen, to = self.target.get(pc >> 2 & 0x3F, (None, None))
            if seen == pc:
                return to, to
        return fall, fall

    def update(self, pc, insn, after):
        taken = after != pc + 4 & M32
        if insn & 0x7F == 0x63:
            old = self.count.get(pc >> 2 & 0xFF, 1)
            self.count[pc >> 2 & 0xFF] = min(old + 1, 3) if taken else max(old - 1, 0)
        if taken:
            self.target[pc >> 2 & 0x3F] = (pc, after)


# ---------- 規格第 5 節的公式 ----------
class Formula:
    """slots 是 (pc, 指令字, 是不是 trap) 的序列。times() 一條一條給出五個週期；走完之後看 total、retired、causes。"""

    def __init__(self, forwarding=True, mul=3, div=34, predictor="none"):
        self.predictor, self.jumps, self.wrong, self.late = Predictor(predictor), 0, 0, 0
        self.forwarding, self.latency = forwarding, {"mul": mul, "div": div}
        self.total, self.retired, self.causes = 0, 0, dict.fromkeys(CAUSES, 0)

    def times(self, slots):
        slots = iter(slots)
        cur = next(slots, None)
        ready = {}         # 暫存器 → 它的值最早能讓誰在哪個週期進 EX
        prev = None        # 上一條的五個週期
        again = None       # 上一條之後要重新抓：(原因, 哪個週期)
        updates = []       # 還沒寫進表的：(在 EX 的週期, pc, 指令字, 下一條)
        while cur is not None:
            after = next(slots, None)
            pc, insn, trap = cur
            reads, rd, kind = ((), 0, "drain") if trap else fields(insn)
            free = prev[3] if prev else 3                                 # EX 空出來
            front = again[1] + 2 if again else free                       # 重新抓的話，要走過 IF、ID
            data = max((ready.get(x, 0) for x in reads if x), default=0)
            drain = prev[4] + 1 if kind == "drain" and prev else 0
            ex = max(free, front, data, drain)
            fetch = again[1] if again else prev[1] if prev else 1
            first = (fetch, max(fetch + 1, prev[2]) if prev else 2)
            mem = ex + self.latency.get(kind, 1)
            prev = (*first, ex, mem, mem + 1)
            # 停頓分給原因：先算重新抓的，剩下的才算在等值或排空上；同時發生的只算一次。
            if again:
                self.causes[again[0]] += max(0, front - free)
            self.causes["drain" if kind == "drain" else "data"] += ex - max(free, front)
            self.causes["multi"] += mem - ex - 1
            self.causes["drain"] += trap
            self.retired += not trap
            if rd:
                ready[rd] = mem + (kind == "load") if self.forwarding else mem + 2
            again = None
            if kind == "drain":
                again = ("drain", mem + 2)
            elif kind == "jump":
                # 進 IF 的時候猜；看得到的是「在那之前的週期」已經在 EX 更新過的。
                while updates and updates[0][0] < fetch:
                    self.predictor.update(*updates.pop(0)[1:])
                real = after[0] if after else pc + 4 & M32
                at_if, at_id = self.predictor.guess(pc, insn)
                self.jumps += 1
                if real != at_id:
                    self.wrong += 1
                    again = ("control", mem)
                elif at_if != at_id:
                    self.late += 1
                    again = ("control", first[1] + 1)
                updates.append((ex, pc, insn, real))
            self.total = mem + 1
            yield prev
            cur = after

    def line(self):
        c = self.causes
        text = (f"PIPELINE 週期 {self.total} = 退休 {self.retired} + 4 + 資料 {c['data']} + 控制 {c['control']}"
                f" + 排空 {c['drain']} + 多週期 {c['multi']}")
        return f"{text}，CPI {self.total / self.retired if self.retired else 0:.3f}\n" \
               f"PREDICT  跳躍 {self.jumps}：猜錯 {self.wrong}、方向對但目標晚一級 {self.late}"


# ---------- 從逐指令紀錄找出走管線的每一條 ----------
LINE = re.compile(r"^core +\d+: 3 0x([0-9a-f]{8}) \(0x([0-9a-f]{8})\)(?: x(\d+) +0x([0-9a-f]{8}))?(.*)$")
MEPC = re.compile(r"c833_mepc 0x([0-9a-f]{8})")


def next_pc(pc, insn, x, mepc):
    """這一條做完，下一條應該在哪裡。x 是這一條做之前的暫存器。"""
    op, f3, a, b = insn & 0x7F, insn >> 12 & 7, x[insn >> 15 & 31], x[insn >> 20 & 31]
    if op == 0x6F:
        return direct_target(pc, insn)
    if op == 0x67:
        return a + sext(insn >> 20, 12) & ~1 & M32
    if op == 0x63:
        less = sext(a, 32) < sext(b, 32) if f3 < 6 else a < b
        taken = (a == b if f3 < 2 else less) != bool(f3 & 1)
        return direct_target(pc, insn) if taken else pc + 4 & M32
    if insn == 0x30200073:
        return mepc
    return pc + 4 & M32


def slots(lines):
    """逐指令紀錄 → (pc, 指令字, trap)。"""
    x, mepc, want = [0] * 32, 0, None
    for n, text in enumerate(lines, 1):
        m = LINE.match(text.rstrip("\n"))
        if not m:
            raise TraceError(f"第 {n} 行看不懂：{text.rstrip()[:80]}")
        pc, insn = int(m[1], 16), int(m[2], 16)
        if want is not None and pc != want:
            yield want, 0, True  # 在 want 那裡進了 trap：mepc 指向它
            mepc = want
        yield pc, insn, False
        want = next_pc(pc, insn, x, mepc)
        if m[3]:
            x[int(m[3])] = int(m[4], 16)
        w = MEPC.search(m[5])
        if w:
            mepc = int(w[1], 16)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--trace", required=True)
    ap.add_argument("--forwarding", choices=("on", "off"), default="on")
    ap.add_argument("--mul", type=int, default=3)
    ap.add_argument("--div", type=int, default=34)
    ap.add_argument("--predictor", choices=PREDICTORS, default="none")
    args = ap.parse_args(argv)
    if min(args.mul, args.div) < 1:
        ap.error("--mul、--div 至少是 1")
    f = Formula(args.forwarding == "on", args.mul, args.div, args.predictor)
    try:
        with open(args.trace, encoding="utf-8") as fp:
            for _ in f.times(slots(fp)):
                pass
    except (OSError, UnicodeDecodeError, TraceError) as e:
        print(f"無法計算：{e}", file=sys.stderr)
        return 2
    if not f.total:
        print("無法計算：紀錄是空的", file=sys.stderr)
        return 2
    print(f.line())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
