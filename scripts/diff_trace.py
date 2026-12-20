#!/usr/bin/env python3
"""scripts/diff_trace.py — 比對兩份逐指令紀錄（本模型的 --trace、Spike 的 --log-commits），指出第一個分歧點。

用法：
  scripts/diff_trace.py --ours <紀錄> --ref <紀錄> --entry <位址> --tohost <位址>
                        [--ours-name 本模型] [--ref-name Spike]

比對前先把兩邊都「正規化」（normalize，純函式，有測試）：
  1. 從第一次執行到 ELF 入口的那一行開始（Spike 先跑開機 ROM，本模型沒有）。
  2. 到第一次寫 tohost 的那一行為止（Spike 之後還會繞幾圈才停）。
  3. 不比 x0 的寫入（Spike 本來就不印，這裡再保險一次）。
  4. 有兩種 CSR 讀到的值不比（D19）：
     - 計數器（cycle、instret、mcycle、minstret 與高半部）：兩邊差在開機 ROM 的那幾條，和指令做得對不對無關；
     - 實作的身分（mvendorid、marchid、mimpid）：Spike 的 marchid 是 5（登記給 Spike 的編號），本模型是 0。
每一條比 pc、指令字、寫入的暫存器與值、CSR 的寫入、記憶體的位址與寫入的值。

結束碼：0 = 相同、1 = 有分歧（印出第一個）、2 = 無法比對（讀不到檔案、格式不對、找不到入口）。
"""
import argparse
import re
import sys
from dataclasses import dataclass, field

# 計數器：讀到的值和「之前跑了幾條」有關。
COUNTER_CSRS = {0xB00, 0xB02, 0xB80, 0xB82, 0xC00, 0xC01, 0xC02, 0xC80, 0xC81, 0xC82}
# 實作的身分：每個實作各自的編號。mhartid 不在裡面：兩邊都是 0 號 hart，照樣比。
ID_CSRS = {0xF11, 0xF12, 0xF13}
UNCOMPARED_READS = COUNTER_CSRS | ID_CSRS


class TraceError(Exception):
    """紀錄的格式不對、或找不到入口：沒辦法比。"""


class _Ignored:
    def __repr__(self):
        return "（不比）"


IGNORED = _Ignored()  # 正規化之後「這個值不比」的記號


@dataclass
class Entry:
    pc: int
    insn: int
    regs: dict = field(default_factory=dict)  # 編號 → 值
    csrs: dict = field(default_factory=dict)  # 位址 → 值
    mem: tuple = None  # (位址, 寫入的值；讀取是 None)
    line: str = ""

    def key(self):
        return (self.pc, self.insn, self.regs, self.csrs, self.mem)


HEAD = re.compile(r"^core\s+\d+: \d 0x([0-9a-f]+) \(0x([0-9a-f]+)\)(.*)$")
TOKEN = re.compile(r"\s*(?:x(\d+)\s+0x([0-9a-f]+)|c(\d+)_\w+\s+0x([0-9a-f]+)|"
                   r"mem\s+0x([0-9a-f]+)(?:\s+0x([0-9a-f]+))?)")


def parse_line(line):
    """一行紀錄 → Entry；不是指令的行（Spike 的其他訊息、空行）回傳 None。"""
    line = line.rstrip("\n")
    m = HEAD.match(line)
    if not m:
        if line.startswith("core"):
            raise TraceError("看不懂這一行：" + line)
        return None
    e = Entry(int(m.group(1), 16), int(m.group(2), 16), line=line)
    rest = m.group(3)
    pos = 0
    while pos < len(rest):
        t = TOKEN.match(rest, pos)
        if not t or t.end() == pos:
            raise TraceError("看不懂這一行：" + line)
        if t.group(1) is not None:
            e.regs[int(t.group(1))] = int(t.group(2), 16)
        elif t.group(3) is not None:
            e.csrs[int(t.group(3))] = int(t.group(4), 16)
        else:
            e.mem = (int(t.group(5), 16), int(t.group(6), 16) if t.group(6) else None)
        pos = t.end()
    return e


def reads_uncompared_csr(insn):
    """insn 是讀「值不比」的 CSR 的指令嗎（opcode SYSTEM、funct3 ≠ 0、CSR 位址在 UNCOMPARED_READS）。"""
    return insn & 0x7F == 0x73 and (insn >> 12) & 7 != 0 and (insn >> 20) in UNCOMPARED_READS


def write_depends_on_old_value(insn):
    """CSRRS／CSRRC（含立即數版）寫進去的值 = 舊值做位元運算，和舊值有關；CSRRW／CSRRWI 不是。"""
    return (insn >> 12) & 3 in (2, 3)


def normalize(entries, entry, tohost):
    """照模組開頭的四條規則整理一份紀錄。entries 是 parse_line 的結果（已去掉 None）。

    計數器被寫的時候（csrw minstret），寫進去的值照樣比；只有讀到的值、以及由舊值算出的寫入
    （csrs／csrc）不比。回傳 (整理過的紀錄, 有沒有寫到 tohost)。
    """
    start = next((i for i, e in enumerate(entries) if e.pc == entry), None)
    if start is None:
        raise TraceError("紀錄裡沒有執行到入口 0x%08x 的指令" % entry)
    out = []
    reached = False
    for e in entries[start:]:
        regs = {r: v for r, v in e.regs.items() if r != 0}
        csrs = dict(e.csrs)
        if reads_uncompared_csr(e.insn):
            regs = {r: IGNORED for r in regs}
            if write_depends_on_old_value(e.insn):
                csrs = {c: (IGNORED if c in COUNTER_CSRS else v) for c, v in csrs.items()}
        out.append(Entry(e.pc, e.insn, regs, csrs, e.mem, e.line))
        if e.mem and e.mem[0] == tohost and e.mem[1] is not None:
            reached = True
            break  # 寫 tohost：程式的結果出來了
    return out, reached


def read_trace(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return [e for e in (parse_line(l) for l in f) if e is not None]
    except OSError as err:
        raise TraceError("讀不到 %s：%s" % (path, err.strerror)) from None


def describe(a, b, na, nb):
    """同一條（pc、指令相同）的內容哪裡不同，一項一行。"""
    out = []
    fmt = lambda v: "（沒有）" if v is None else ("（不比）" if v is IGNORED else "0x%08x" % v)
    for r in sorted(set(a.regs) | set(b.regs)):
        if a.regs.get(r) != b.regs.get(r):
            out.append("  x%d：%s %s，%s %s" % (r, na, fmt(a.regs.get(r)), nb, fmt(b.regs.get(r))))
    for c in sorted(set(a.csrs) | set(b.csrs)):
        if a.csrs.get(c) != b.csrs.get(c):
            out.append("  CSR 0x%03x：%s %s，%s %s" % (c, na, fmt(a.csrs.get(c)), nb, fmt(b.csrs.get(c))))
    if a.mem != b.mem:
        m = lambda x: "（沒有）" if x is None else ("讀 0x%08x" % x[0] if x[1] is None
                                                  else "寫 0x%08x ← 0x%x" % x)
        out.append("  記憶體：%s %s，%s %s" % (na, m(a.mem), nb, m(b.mem)))
    return out


def compare(ours, ref, na="本模型", nb="Spike", both_unfinished=False):
    """回傳 (結束碼, 訊息)。both_unfinished：兩邊都沒寫 tohost（跑到步數上限），只比到較短的一邊。

    兩邊的上限算法不同（Spike 的上限包含開機 ROM 的幾條、本模型的包含發生例外的步數），
    所以跑到上限時行數本來就會差一點，不能當成分歧。
    """
    for i, (a, b) in enumerate(zip(ours, ref), start=1):
        if a.key() == b.key():
            continue
        prev = "（這是第一條）" if i == 1 else "上一條 pc=0x%08x" % ours[i - 2].pc
        lines = ["不同：第 %d 條（%s）" % (i, prev)]
        if (a.pc, a.insn) != (b.pc, b.insn):
            lines.append("  pc／指令：%s 0x%08x（0x%08x），%s 0x%08x（0x%08x）"
                         % (na, a.pc, a.insn, nb, b.pc, b.insn))
        else:
            lines.append("  pc=0x%08x（0x%08x）" % (a.pc, a.insn))
            lines += describe(a, b, na, nb)
        lines += ["  %s：%s" % (na, a.line), "  %s：%s" % (nb, b.line)]
        return 1, "\n".join(lines)
    if both_unfinished:
        n = min(len(ours), len(ref))
        return 0, "相同：前 %d 條逐指令一致（兩邊都沒有寫 tohost，比到較短的一邊為止）" % n
    if len(ours) != len(ref):
        short, long_, ns, nl = (ours, ref, na, nb) if len(ours) < len(ref) else (ref, ours, nb, na)
        nxt = long_[len(short)]
        # 中文與英文名字之間空一格：「Spike 在」、「本模型在」。
        sp = lambda name: name + " " if name[-1:].isascii() else name
        return 1, ("不同：%s在第 %d 條之後就沒有了，%s還有 %d 條，下一條是 pc=0x%08x（0x%08x）"
                   % (sp(ns), len(short), sp(nl), len(long_) - len(short), nxt.pc, nxt.insn))
    return 0, "相同：%d 條逐指令一致" % len(ours)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--ours", required=True)
    ap.add_argument("--ref", required=True)
    ap.add_argument("--entry", required=True, type=lambda s: int(s, 0))
    ap.add_argument("--tohost", required=True, type=lambda s: int(s, 0))
    ap.add_argument("--ours-name", default="本模型")
    ap.add_argument("--ref-name", default="Spike")
    try:
        args = ap.parse_args(argv)
    except SystemExit as e:
        return 2 if e.code else 0
    try:
        ours, ours_done = normalize(read_trace(args.ours), args.entry, args.tohost)
        ref, ref_done = normalize(read_trace(args.ref), args.entry, args.tohost)
    except TraceError as err:
        print("無法比對：%s" % err, file=sys.stderr)
        return 2
    rc, msg = compare(ours, ref, args.ours_name, args.ref_name,
                      both_unfinished=not ours_done and not ref_done)
    print(msg)
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
