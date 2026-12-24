"""scripts/shrink.py 的測試（Step 30）：刪減的方法本身、程式的分段、還是不是同一種錯。"""
import os
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import shrink  # noqa: E402


class Ddmin(unittest.TestCase):
    def test_a_hundred_lines_down_to_the_two_that_matter(self):
        lines = [f"第 {i} 行" for i in range(100)]
        lines[13], lines[77] = "A", "B"
        asked = []

        def fails(sub):
            asked.append(len(sub))
            return "A" in sub and "B" in sub
        self.assertEqual(shrink.ddmin(lines, fails), ["A", "B"])
        self.assertLess(len(asked), 150)  # 一行一行試要 100 次以上，而且每次都很長

    def test_order_is_kept_and_nothing_removable_is_left(self):
        need = {3, 4, 50, 98}
        out = shrink.ddmin(list(range(100)), lambda s: need <= set(s))
        self.assertEqual(out, sorted(need))

    def test_the_same_question_is_never_asked_twice(self):
        seen = []

        def fails(sub):
            self.assertNotIn(tuple(sub), seen)
            seen.append(tuple(sub))
            return len(sub) >= 3
        self.assertEqual(len(shrink.ddmin(list(range(20)), fails)), 3)

    def test_everything_can_go(self):
        self.assertEqual(shrink.ddmin([1, 2, 3], lambda s: True), [])


PROGRAM = """# scripts/gen_random_rv32.py --seed 1 --length 3
#include "random_env.S"
    RANDOM_BEGIN
    li x1, 0x5
    bne x1, x0, L1
    add x2, x1, x1
    sub x3, x2, x1
L1:
    sra x4, x3, x1
    RANDOM_END
    RANDOM_DATA
    .word 0x1
"""


class Program(unittest.TestCase):
    def test_labels_stay_where_they_are_until_nobody_uses_them(self):
        head, body, tail = shrink.split_program(PROGRAM)
        self.assertEqual(body[0], "    li x1, 0x5")
        self.assertIn("RANDOM_END", tail[0])
        # 刪掉中間兩條：標籤還在，分支照樣有地方跳。
        kept = [l for l in body if "add" not in l and "sub" not in l]
        self.assertEqual(shrink.join_program(head, kept, tail).count("L1"), 2)
        # 分支也刪掉：沒有人用的標籤跟著消失。
        kept = [l for l in kept if "bne" not in l]
        self.assertNotIn("L1", shrink.join_program(head, kept, tail))

    def test_every_register_starts_at_zero(self):
        """設初值的 li 被刪掉時，不能讀到開機後的殘值（本模型和 Spike 不同）：外框先全部清成 0，只加一次。"""
        head, body, tail = shrink.split_program(PROGRAM)
        self.assertEqual(head[-2:], ["    RANDOM_BEGIN", "    RANDOM_ZERO"])
        again = shrink.split_program(shrink.join_program(head, body, tail))
        self.assertEqual(again, (head, body, tail))

    def test_only_instructions_are_counted(self):
        self.assertEqual(shrink.instructions(shrink.split_program(PROGRAM)[1]), 5)

    def test_not_a_random_program(self):
        with self.assertRaises(shrink.Unusable):
            shrink.split_program("    nop\n")


class Kind(unittest.TestCase):
    """哪一種錯：diff_trace.py 的輸出 → 一句話。"""
    LOG = "core   0: 3 0x80000100 (0x002081b3) x3  0x00000003\ncore   0: 3 0x80000200 (0x00208463)\n"

    def test_same_place_different_value(self):
        out = "不同：第 9 條（上一條 pc=0x80000100）\n  pc=0x80000104（0x4020d1b3）\n  x3：本模型 0x1，Spike 0x2"
        self.assertEqual(shrink.kind_of(out, self.LOG), "sra 的結果不同")

    def test_only_one_side_traps(self):
        """lw 在本模型進了 trap：紀錄裡看不到它，但 Spike 那邊有。錯的是 lw，不是前面的 add。"""
        out = "不同：第 9 條（上一條 pc=0x80000100）\n  pc／指令：本模型 0x80000800（0x34011173），Spike 0x80000104（0x0000a183）"
        self.assertEqual(shrink.kind_of(out, self.LOG), "lw 只有一邊進了 trap")

    def test_branch_goes_the_wrong_way(self):
        out = "不同：第 9 條（上一條 pc=0x80000200）\n  pc／指令：本模型 0x80000204（0x00000013），Spike 0x80000208（0x00000013）"
        self.assertEqual(shrink.kind_of(out, self.LOG), "beq 之後走到不同的地方")


class CommandLine(unittest.TestCase):
    """假的 bitexact 與比對腳本：比對腳本直接看程式裡有哪些指令。"""

    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.d = Path(d.name)
        (self.d / "bitexact").write_text("#!/bin/sh\n")
        (self.d / "p.S").write_text(PROGRAM)

    def run_tool(self, checker, *args):
        # 假的檢查：第一個參數是 .S；印出錯在哪種指令，結束碼 1 = 不同、0 = 相同。
        c = self.d / "check"
        c.write_text("#!/usr/bin/env python3\nimport sys\ntext = open(sys.argv[1]).read()\n" + checker)
        for f in (c, self.d / "bitexact"):
            f.chmod(f.stat().st_mode | stat.S_IXUSR)
        r = subprocess.run([sys.executable, str(ROOT / "scripts" / "shrink.py"), str(self.d / "p.S"), "--bitexact", str(self.d / "bitexact"),
                            "--check", str(c), "-o", str(self.d / "small.S"), *args], capture_output=True, text=True, env=os.environ)
        return r.returncode, r.stdout + r.stderr

    def body(self):
        return [l.strip() for l in shrink.split_program((self.d / "small.S").read_text())[1]]

    def test_shrinks_and_keeps_the_kind_of_error(self):
        """少了 li 就變成另一種錯（add 錯）：不能縮到那邊去。"""
        rc, out = self.run_tool("if 'sra' in text and 'li' in text: print('sra'); sys.exit(1)\nif 'sra' in text: print('add'); sys.exit(1)\n")
        self.assertEqual(rc, 0, out)
        self.assertEqual(self.body(), ["li x1, 0x5", "sra x4, x3, x1"])
        self.assertRegex(out, r"5 條 → 2 條.*sra")

    def test_time_is_up(self):
        """時間到：拿目前最短的，照樣寫出來，並說還沒縮到底。"""
        rc, out = self.run_tool("if 'sra' in text: print('sra'); sys.exit(1)\n", "--seconds", "0")
        self.assertEqual(rc, 0, out)
        self.assertIn("時間到", out)
        self.assertEqual(len(self.body()), 6)  # 5 條加一個標籤：一條都還沒刪

    def test_a_program_that_does_not_fail(self):
        rc, out = self.run_tool("sys.exit(0)\n")
        self.assertEqual(rc, 2)
        self.assertIn("沒有失敗", out)
        self.assertFalse((self.d / "small.S").exists())

    def test_a_program_that_cannot_be_compared(self):
        rc, out = self.run_tool("print('組譯失敗'); sys.exit(2)\n")
        self.assertEqual(rc, 2)
        self.assertIn("組譯失敗", out)

    def test_bad_arguments(self):
        r = subprocess.run([sys.executable, str(ROOT / "scripts" / "shrink.py"), str(self.d / "nosuch.S"), "--bitexact", str(self.d / "bitexact")],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 2)


if __name__ == "__main__":
    unittest.main()
