"""scripts/golden/pipeline.py 的測試（Step 32）：公式、從逐指令紀錄找 trap、算下一條的 PC。"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "scripts" / "golden"), str(ROOT / "scripts")]
import pipeline  # noqa: E402
import pipeline_cases  # noqa: E402


def line(pc, insn, rest=""):
    return f"core   0: 3 0x{pc:08x} (0x{insn:08x}){rest}\n"


class Formula(unittest.TestCase):
    def test_hand_drawn_cases(self):
        for c in pipeline_cases.load():
            for forwarding in {"on": (True,), "off": (False,), "any": (True, False)}[c.forwarding]:
                f = pipeline.Formula(forwarding, c.mul, c.div, c.predictor)
                times = list(f.times([(r.pc, r.insn, r.trap) for r in c.rows]))
                self.assertEqual((times, f.total), ([r.at for r in c.rows], c.total), c.name)

    def test_causes_add_up(self):
        for c in pipeline_cases.load():
            for forwarding in (True, False):
                f = pipeline.Formula(forwarding, c.mul, c.div, c.predictor)
                list(f.times([(r.pc, r.insn, r.trap) for r in c.rows]))
                self.assertEqual(f.total, f.retired + 4 + sum(f.causes.values()), c.name)

    def test_nothing(self):
        f = pipeline.Formula()
        self.assertEqual((list(f.times([])), f.total), ([], 0))


class NextPc(unittest.TestCase):
    def go(self, insn, a=0, b=0, pc=0x80000100):
        x = [0] * 32
        x[1], x[2] = a, b
        return pipeline.next_pc(pc, insn, x, 0x80000440)

    def test_branches_signed_and_unsigned(self):
        big = 0xFFFFFFFF  # 有號是 -1
        # 都是 b?? x1, x2, +8（指令字由 GNU 組譯器產生）；欄位：指令字, (a, b), 跳不跳
        for insn, ab, taken in ((0x00208463, (5, 5), True), (0x00208463, (5, 6), False),    # beq
                                (0x00209463, (5, 6), True), (0x00209463, (5, 5), False),    # bne
                                (0x0020C463, (big, 1), True), (0x0020C463, (1, big), False),  # blt
                                (0x0020D463, (1, big), True), (0x0020D463, (big, 1), False),  # bge
                                (0x0020E463, (1, big), True), (0x0020E463, (big, 1), False),  # bltu
                                (0x0020F463, (big, 1), True), (0x0020F463, (1, big), False)):  # bgeu
            self.assertEqual(self.go(insn, *ab), 0x80000108 if taken else 0x80000104, hex(insn))

    def test_jumps(self):
        self.assertEqual(self.go(0xFF9FF06F), 0x800000F8)              # jal x0, -8
        self.assertEqual(self.go(0xFFF08067, a=0x80000201), 0x80000200)  # jalr x0, -1(x1)，最低位清掉
        self.assertEqual(self.go(0xFE208CE3, 1, 1), 0x800000F8)        # beq x1, x2, -8
        self.assertEqual(self.go(0x30200073), 0x80000440)              # mret


class Slots(unittest.TestCase):
    def test_trap_is_where_the_next_line_does_not_follow(self):
        # ecall 在 80000004；處理程式把 mepc 加 4 再 mret
        text = [line(0x80000000, 0x00100093, " x1  0x00000001"),
                line(0x80000100, 0x341020F3, " x1  0x80000004"),           # csrr x1, mepc
                line(0x80000104, 0x00408093, " x1  0x80000008"),
                line(0x80000108, 0x34109073, " c833_mepc 0x80000008"),
                line(0x8000010C, 0x30200073, " c784_mstatush 0x00000000 c768_mstatus 0x00001880"),
                line(0x80000008, 0x00100093, " x1  0x00000001")]
        got = list(pipeline.slots(text))
        self.assertEqual([t for t in got if t[2]], [(0x80000004, 0, True)])
        self.assertEqual(len(got), 7)
        self.assertEqual(got[1], (0x80000004, 0, True))

    def test_interrupted_loop_returns_to_the_same_place(self):
        """中斷打斷的地方由 mepc 記著：處理程式沒有寫 mepc，mret 回到那裡。"""
        got = list(pipeline.slots([line(0x80000000, 0x00000013), line(0x80000100, 0x00000013),
                                   line(0x80000104, 0x30200073), line(0x80000004, 0x00000013)]))
        self.assertEqual([t[2] for t in got], [False, True, False, False, False])

    def test_unreadable(self):
        for text in ("core   0: 3 0x8000\n", "PASS\n"):
            with self.assertRaises(pipeline.TraceError):
                list(pipeline.slots([text]))


class Command(unittest.TestCase):
    def run_with(self, text):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "t").write_text(text)
            r = subprocess.run([sys.executable, str(ROOT / "scripts/golden/pipeline.py"), "--trace", f"{d}/t"],
                               capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    def test_line(self):
        rc, out = self.run_with(line(0x80000000, 0x00100093, " x1  0x00000001") + line(0x80000004, 0x00108133, " x2  0x00000002"))
        self.assertEqual((rc, out), (0, "PIPELINE 週期 6 = 退休 2 + 4 + 資料 0 + 控制 0 + 排空 0 + 多週期 0，CPI 3.000\nPREDICT  跳躍 0：猜錯 0、方向對但目標晚一級 0\n"))

    def test_errors(self):
        for text in ("", "xx\n"):
            rc, out = self.run_with(text)
            self.assertEqual(rc, 2)
            self.assertNotIn("Traceback", out)


if __name__ == "__main__":
    unittest.main()
