#!/usr/bin/env python3
"""tests/test_isa_coverage.py — 指令集覆蓋率（scripts/isa_coverage.py，Step 28）：次數和手算的相同、描述檔寫錯會拒收。

用法：python3 tests/test_isa_coverage.py　結束碼：0 = 全過、1 = 有沒過的。
"""
import re
import subprocess
import sys
import tempfile
import unittest
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import diff_trace  # noqa: E402
import isa_coverage as cov  # noqa: E402

COVER = '[[cover]]\ngroup = "{g}"\nspec = "某一節"\nname = "{n}"\nops = {ops}\nwhen = \'{w}\'\n'


def bins(*covers):
    text = "\n".join(COVER.format(g=c[0], n=c[1], ops=str(c[2]).replace("'", '"'), w=c[3]) + (c[4] if len(c) > 4 else "") for c in covers)
    with tempfile.NamedTemporaryFile("w", suffix=".toml", encoding="utf-8") as f:
        f.write(text)
        f.flush()
        return cov.load_bins(f.name)


def trace(lines):
    return [diff_trace.parse_line("core   0: 3 " + line) for line in lines]


def count(b, lines):
    hits = cov.Counters(b).count(trace(lines))
    return {b[i].name: n for i, n in hits.items()}


# 五條指令。右邊是手算的來源值。
FIVE = [
    "0x80000000 (0xfff00093) x1  0xffffffff",   # addi x1, x0, -1     a = 0
    "0x80000004 (0x00100113) x2  0x00000001",   # addi x2, x0, 1      a = 0
    "0x80000008 (0x0020a1b3) x3  0x00000001",   # slt  x3, x1, x2     a = −1、b = 1；x2 是前 1 條寫的、x1 是前 2 條
    "0x8000000c (0x0020b033)",                  # sltu x0, x1, x2     ua 最大，所以不小於；rd = x0
    "0x80000010 (0xfe20c8e3)",                  # blt  x1, x2, −16    −1 < 1 → 跳；目標往後
]


class FiveInstructions(unittest.TestCase):
    def test_every_count_matches_the_hand_calculation(self):
        got = count(bins(
            ("a", "{op}", ["addi", "slt", "sltu", "blt", "add"], "True"),
            ("b", "{op} rd=0", ["addi", "slt", "sltu"], "rd == 0"),
            ("c", "{op} 負正", ["slt", "sltu", "blt"], "a < 0 and b > 0"),
            ("d", "{op} 無號", ["sltu"], "ua == 0xffffffff and ub == 1"),
            ("e", "{op} d1={n}", ["slt"], "d1 == n", "each = { n = [1, 2, 3] }\n"),
            ("f", "{op} d2={n}", ["slt"], "d2 == n", "each = { n = [1, 2, 3] }\n"),
            ("g", "{op} 往後跳", ["blt"], "taken and imm == -16"),
            ("h", "{op} 不跳", ["blt"], "not taken"),
            ("i", "addi imm {n}", ["addi"], "imm == n", "each = { n = [-1, 1] }\n")), FIVE)
        self.assertEqual(got, {"addi": 2, "slt": 1, "sltu": 1, "blt": 1, "sltu rd=0": 1, "slt 負正": 1, "sltu 負正": 1, "blt 負正": 1,
                               "sltu 無號": 1, "slt d1=2": 1, "slt d2=1": 1, "blt 往後跳": 1, "addi imm -1": 1, "addi imm 1": 1})

    def test_two_traces_add_up(self):
        b = bins(("a", "{op}", ["addi", "slt"], "True"))
        c = cov.Counters(b)
        one, two = c.count(trace(FIVE)), c.count(trace(FIVE[:1]))
        self.assertEqual({b[i].name: n for i, n in (one + two).items()}, {"addi": 3, "slt": 1})

    def test_sources_are_read_before_the_write(self):
        """addi x1, x1, 1：a 是加之前的值，d1 是前一條，不是自己。"""
        got = count(bins(("a", "a={n}", ["addi"], "rd == rs1 and a == n", "each = { n = [-1, 0] }\n"), ("b", "自己", ["addi"], "rd == rs1 and d1 == 1")),
                    [FIVE[0], "0x80000004 (0x00108093) x1  0x00000000"])
        self.assertEqual(got, {"a=-1": 1, "自己": 1})

    def test_registers_do_not_leak_between_traces(self):
        b = bins(("a", "x1 是 −1", ["slt"], "a == -1"))
        c = cov.Counters(b)
        self.assertEqual(sum(c.count(trace(FIVE)).values()), 1)
        self.assertEqual(sum(c.count(trace(FIVE[2:3])).values()), 0)


class Traps(unittest.TestCase):
    CAUSE = ("t", "mcause={c}", ["trap"], "mcause == c", "each = { c = [2, 11] }\n")

    def test_a_trap_is_counted_when_the_handler_reads_mcause(self):
        """出例外的指令不退休、紀錄裡沒有：看到 PC 沒有照順序走，而且之後讀了 mcause。"""
        got = count(bins(self.CAUSE), ["0x80000000 (0x00000013)",                  # nop；0x80000004 是非法指令，跳到 0x80000100
                                       "0x80000100 (0x34202273) x4  0x00000002",   # csrr x4, mcause
                                       "0x80000104 (0x34202273) x4  0x00000002"])  # 再讀一次，不是另一次例外
        self.assertEqual(got, {"mcause=2": 1})

    def test_reading_mcause_without_a_trap_does_not_count(self):
        self.assertEqual(count(bins(self.CAUSE), ["0x80000000 (0x00000013)", "0x80000004 (0x34202273) x4  0x00000002"]), {})

    def test_a_taken_branch_and_mret_are_not_traps(self):
        got = count(bins(self.CAUSE), ["0x80000000 (0x00000463)",                  # beq x0, x0, +8
                                       "0x80000008 (0x30200073)",                  # mret：不知道 mepc（紀錄從中間開始）就不猜
                                       "0x80000100 (0x34202273) x4  0x00000002"])
        self.assertEqual(got, {})

    def test_a_trap_right_after_mret(self):
        """mret 回去的那一條馬上又出例外：mret 該去的地方（mepc）要自己記著，才看得出沒有照順序走。"""
        handler = ["0x80000100 (0x34202273) x4  0x0000000b",   # csrr x4, mcause
                   "0x80000104 (0x341022f3) x5  {at}",         # csrr x5, mepc
                   "0x80000108 (0x00428293) x5  {back}",       # addi x5, x5, 4
                   "0x8000010c (0x34129073)",                  # csrw mepc, x5
                   "0x80000110 (0x30200073)"]                  # mret
        one = [line.format(at="0x80000004", back="0x80000008") for line in handler]
        two = [line.format(at="0x80000008", back="0x8000000c") for line in handler]
        got = count(bins(self.CAUSE), ["0x80000000 (0x00000013)", *one, *two, "0x8000000c (0x00000013)"])  # 0x80000004、08 是兩個 ecall
        self.assertEqual(got, {"mcause=11": 2})

    def test_mret_goes_back_to_the_instruction_that_trapped(self):
        """處理程式沒寫 mepc（例如中斷）：回到例外發生的地方，不是另一次例外。"""
        got = count(bins(self.CAUSE), ["0x80000000 (0x00000013)", "0x80000100 (0x34202273) x4  0x0000000b", "0x80000104 (0x30200073)",
                                       "0x80000004 (0x00000013)", "0x80000008 (0x34202273) x4  0x0000000b"])
        self.assertEqual(got, {"mcause=11": 1})


class Loads(unittest.TestCase):
    def test_the_value_is_the_bytes_in_memory(self):
        """lb 補了符號，v 還是記憶體裡的那個位元組；rd = x0 時紀錄裡沒有值。"""
        got = count(bins(("l", "lb 最高位元", ["lb"], "v >> 7 == 1"), ("l", "位址 {k}", ["lb"], "addr % 4 == k", "each = { k = [1, 3] }\n")),
                    ["0x80000000 (0x00310083) x1  0xffffff80 mem 0x80002003", "0x80000004 (0x00110003) mem 0x80002001"])
        self.assertEqual(got, {"lb 最高位元": 1, "位址 3": 1, "位址 1": 1})


class SpecErrors(unittest.TestCase):
    def refuse(self, pattern, *covers):
        with self.assertRaisesRegex(cov.SpecError, pattern):
            bins(*covers)

    def test_rejected(self):
        self.refuse("重複的名字：add", ("a", "add", ["add"], "True"), ("b", "add", ["add"], "True"))
        self.refuse("看不懂", ("a", "x", ["add"], "a <"))
        self.refuse("addi 沒有 rs2", ("a", "x", ["addi"], "rs2 == 0"))
        self.refuse("csrrwi 沒有 d1", ("a", "x", ["csrrwi"], "d1 == 1"))   # 立即數的那三條沒有來源暫存器
        self.refuse("名字.*沒有 n", ("a", "{op} {n}", ["add"], "True"))
        self.refuse("沒有 open", ("a", "x", ["add"], "open(1)"))
        self.refuse("不認得指令 addx", ("a", "x", ["addx"], "True"))
        self.refuse("不認得", ("a", "x", ["add"], "True", 'whn = "a"\n'))

    def test_every_bin_needs_a_source(self):
        with tempfile.NamedTemporaryFile("w", suffix=".toml", encoding="utf-8") as f:
            f.write(COVER.format(g="a", n="x", ops='["add"]', w="True").replace("某一節", " "))
            f.flush()
            with self.assertRaisesRegex(cov.SpecError, "規格的出處"):
                cov.load_bins(f.name)


class Repository(unittest.TestCase):
    def test_the_checked_in_spec_loads(self):
        b = cov.load_bins(cov.BINS)
        self.assertGreater(len(b), 400)

    def test_decoder_knows_every_encoding_in_the_vector_file(self):
        """test/vectors/decode.txt 是用 GNU 的組譯器與反組譯器產生的：這裡的解碼器認出來的名字要和它一樣。"""
        n = 0
        for line in (ROOT / "test" / "vectors" / "decode.txt").read_text().splitlines():
            m = re.match(r"^([0-9a-f]{8})\s+(\S+)", line)
            if m and m[2].replace("_", ".").lower() in cov.FORMAT:
                self.assertEqual(cov.decode(int(m[1], 16))[0], m[2].replace("_", ".").lower(), line)
                n += 1
        self.assertGreater(n, 50)


class CommandLine(unittest.TestCase):
    def run_tool(self, *args):
        return subprocess.run([sys.executable, str(ROOT / "scripts" / "isa_coverage.py"), *args], capture_output=True, text=True)

    def test_columns_merge_and_missing(self):
        with tempfile.TemporaryDirectory() as d:
            for name, lines in (("x", FIVE[:2]), ("y", FIVE)):
                (Path(d) / name).write_text("".join(f"core   0: 3 {l}\n" for l in lines))
            (Path(d) / "b.toml").write_text(COVER.format(g="甲", n="{op}", ops='["addi", "slt", "add"]', w="True")
                                            + COVER.format(g="甲", n="不可能", ops='["add"]', w="True") + 'skip = "某個理由"\n', encoding="utf-8")
            r = self.run_tool("--bins", f"{d}/b.toml", "--set", "左", f"{d}/x", "--set", "右", f"{d}/y", "--missing")
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertRegex(r.stdout, r"合計 +3 +1（33.3%） +2（66.7%） +2（66.7%）")
            self.assertIn("另外 1 個不算進分母：\n  某個理由：不可能", r.stdout)
            self.assertIn("還沒發生過：1 個\n  甲｜add（某一節）", r.stdout)
            # 整組都不算進分母：印得出來；算不下去的條件：結束碼 2，不是一長串 Python 的錯誤。
            (Path(d) / "s.toml").write_text(COVER.format(g="甲", n="{op}", ops='["addi"]', w="True")
                                            + COVER.format(g="乙", n="不可能", ops='["add"]', w="True") + 'skip = "理由"\n', encoding="utf-8")
            r = self.run_tool("--bins", f"{d}/s.toml", "--set", "左", f"{d}/x")
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertRegex(r.stdout, r"乙 +0 +-")
            (Path(d) / "k.toml").write_text(COVER.format(g="甲", n="查表", ops='["addi"]', w='{1: 2}[rd + 100]'), encoding="utf-8")
            r = self.run_tool("--bins", f"{d}/k.toml", "--set", "左", f"{d}/x")
            self.assertEqual(r.returncode, 2)
            self.assertIn("查表", r.stderr)
            # 下限：低於它就紅，說是哪一欄；比它高只提醒可以調高。
            for left, right, rc, say in ((1, 2, 0, ""), (1, 3, 1, "右：3 → 2"), (0, 2, 0, "左：0 → 1，可以把下限調高")):
                (Path(d) / "f.toml").write_text(f'[isa]\n"左" = {left}\n"右" = {right}\n', encoding="utf-8")
                r = self.run_tool("--bins", f"{d}/b.toml", "--set", "左", f"{d}/x", "--set", "右", f"{d}/y", "--floor", f"{d}/f.toml")
                self.assertEqual(r.returncode, rc, r.stdout + r.stderr)
                self.assertIn(say, r.stdout)
            (Path(d) / "f.toml").write_text('[isa]\n"中" = 1\n', encoding="utf-8")  # 對不到任何一欄：下限形同沒有
            r = self.run_tool("--bins", f"{d}/b.toml", "--set", "左", f"{d}/x", "--floor", f"{d}/f.toml")
            self.assertEqual(r.returncode, 2, r.stdout)
            self.assertIn("中", r.stderr)
            (Path(d) / "z").write_text("core   0: 3 0x80000000 (0xffffffff)\n")
            self.assertEqual(self.run_tool("--set", "a", f"{d}/z").returncode, 1)
            self.assertEqual(self.run_tool("--set", "a").returncode, 2)


if __name__ == "__main__":
    unittest.main()
