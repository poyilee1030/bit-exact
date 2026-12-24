"""scripts/rtl_coverage.py 的測試（Step 29）：讀計數檔、合併、和理由對帳。"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import rtl_coverage as cov  # noqa: E402

RTL = ROOT / "rtl"


def point(hits, **f):
    """一筆 Verilator 的紀錄：t 種類、f 檔案、l 行、n 欄、o 名字、h 階層。"""
    return "C '" + "".join(f"\x01{k}\x02{v}" for k, v in f.items()) + f"' {hits}\n"


def toggle(n, name, file="pe.sv", h="TOP.a"):
    return point(n, f=RTL / file, l=1, n=1, t="toggle", page="v_toggle/x", o=name, h=h)


class Tool(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.d = Path(d.name)

    def dat(self, name, *points):
        p = self.d / name
        p.write_text("# SystemC::Coverage-3\n" + "".join(points), encoding="utf-8")
        return p

    def run_tool(self, *sets, reasons=""):
        (self.d / "r.toml").write_text(reasons, encoding="utf-8")
        args = [a for name, *files in sets for a in ("--set", name, *map(str, files))]
        r = subprocess.run([sys.executable, str(ROOT / "scripts" / "rtl_coverage.py"), *args, "--reasons", str(self.d / "r.toml")],
                           capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr


class Counting(Tool):
    def test_any_copy_of_a_module_counts(self):
        """同一個模組的兩份，一份碰到就算；兩欄各自數，合併取聯集。"""
        a = self.dat("a", toggle(0, "x[0]:0->1", h="TOP.u0"), toggle(3, "x[0]:0->1", h="TOP.u1"), toggle(0, "x[0]:1->0"))
        b = self.dat("b", toggle(0, "x[0]:0->1"), toggle(1, "x[0]:1->0"))
        rc, out = self.run_tool(("左", a), ("右", b))
        self.assertEqual(rc, 0, out)
        self.assertRegex(out, r"翻轉 +2 +0 +1（50.0%） +1（50.0%） +2（100.0%）")

    def test_checkers_and_library_files_are_left_out(self):
        a = self.dat("a", toggle(1, "x:0->1"), toggle(0, "y:0->1", file="sva/dma_sva.sv"),
                     point(0, f="/usr/share/verilator_std.sv", l=1, n=1, t="line", o="if", h="TOP"),
                     point(0, f=RTL / "cov/npu_core_cov.sv", l=1, n=1, t="covergroup", o="", h="npu_core_cov#(8).g.k_m.<auto_1,auto_2>"))
        rc, out = self.run_tool(("左", a))
        self.assertEqual(rc, 1)
        self.assertIn("沒碰到、也沒有理由：1 個\n  情況｜npu_core_cov.sv｜npu_core_cov.g.k_m.<1,2>", out)

    def test_holes_are_grouped_by_signal(self):
        points = [toggle(0, f"x[{b}]:{e}") for b in (0, 1, 2, 5) for e in ("0->1", "1->0")] + [toggle(0, "x[7]:1->0"), toggle(1, "x[7]:0->1")]
        points += [toggle(int(i == 1), f"y[{i}][3]:{e}") for i in range(3) for e in ("0->1", "1->0")]
        rc, out = self.run_tool(("左", self.dat("a", *points)))
        self.assertEqual(rc, 1)
        self.assertIn("  翻轉｜pe.sv｜x 位元 0-2,5\n  翻轉｜pe.sv｜x 位元 7（只缺 1→0）\n  翻轉｜pe.sv｜y[0,2] 位元 3\n", out)


    def test_floor(self):
        a = self.dat("a", toggle(1, "x[0]:0->1"), toggle(1, "x[1]:0->1"))
        for floor, rc, say in ((2, 0, "都在下限以上"), (3, 1, "低於下限：翻轉：合併：3 → 2"), (1, 0, "可以把下限調高")):
            (self.d / "f.toml").write_text(f'[rtl]\n"翻轉：合併" = {floor}\n', encoding="utf-8")
            got, out = self.run_tool(("左", a), ("右", a, "--floor", self.d / "f.toml"))
            self.assertEqual(got, rc, out)
            self.assertIn(say, out)


class Reasons(Tool):
    NEVER = '[[never]]\nkind = "toggle"\nname = "x"\n{more}why = "因為"\n'

    def test_a_reason_removes_the_point_from_the_total(self):
        a = self.dat("a", toggle(0, "x[1]:0->1"), toggle(1, "x[0]:0->1"))
        rc, out = self.run_tool(("左", a), reasons=self.NEVER.format(more="bits = 1\n"))
        self.assertEqual(rc, 0, out)
        self.assertRegex(out, r"翻轉 +2 +1 +1（100.0%）")

    def test_a_reason_that_turns_out_wrong_is_reported(self):
        a = self.dat("a", toggle(1, "x[1]:0->1"))
        rc, out = self.run_tool(("左", a), reasons=self.NEVER.format(more='bits = "0-3"\n'))
        self.assertEqual(rc, 1)
        self.assertIn("理由說不會發生，卻發生了：1 個\n  翻轉｜pe.sv｜x 位元 1", out)

    def test_a_reason_without_a_signal_is_reported(self):
        rc, out = self.run_tool(("左", self.dat("a", toggle(1, "y[1]:0->1"))), reasons=self.NEVER.format(more=""))
        self.assertEqual(rc, 1)
        self.assertIn("理由對不到任何東西：x（因為）", out)

    def test_a_constant_may_rise_once_but_never_falls(self):
        text = self.NEVER.format(more="constant = true\n")
        self.assertEqual(self.run_tool(("左", self.dat("a", toggle(1, "x[1]:0->1"), toggle(0, "x[1]:1->0"))), reasons=text)[0], 0)
        self.assertEqual(self.run_tool(("左", self.dat("a", toggle(1, "x[1]:0->1"), toggle(1, "x[1]:1->0"))), reasons=text)[0], 1)

    def test_item_picks_one_element_of_an_array(self):
        a = self.dat("a", toggle(0, "x[0][5]:0->1"), toggle(1, "x[1][5]:0->1"))
        self.assertEqual(self.run_tool(("左", a), reasons=self.NEVER.format(more="item = 0\n"))[0], 0)
        self.assertEqual(self.run_tool(("左", a), reasons=self.NEVER.format(more=""))[0], 1)

    def test_a_line_is_recognised_by_its_source_text(self):
        """理由認的是那一行寫什麼，不是第幾行。"""
        n = next(i for i, t in enumerate((RTL / "npu_core.sv").read_text().splitlines(), 1) if "default: next = IDLE;" in t)
        a = self.dat("a", point(0, f=RTL / "npu_core.sv", l=n, n=7, t="line", o="case", h="TOP"))
        rc, out = self.run_tool(("左", a), reasons='[[never]]\nkind = "line"\nname = ".*default: next = IDLE;"\nwhy = "因為"\n')
        self.assertEqual(rc, 0, out)


class Unreadable(Tool):
    def test_exit_2(self):
        good = self.dat("a", toggle(1, "x[1]:0->1"))
        (self.d / "bad").write_text("hello\n")
        cases = [((("左", self.d / "nosuch"),), "", "nosuch"), ((("左", self.d / "bad"),), "", "不是 Verilator"),
                 ((("左",),), "", "至少一個檔案"),
                 ((("左", self.dat("b", point(1, f="x", t="user", o="", h=""))),), "", "不認得的種類"),
                 ((("左", self.dat("c", point(1, f=RTL / "pe.sv", l=99999, n=1, t="line", o="if", h=""))),), "", "要重新量"),
                 ((("左", good),), "never = 3 3", "r.toml"),
                 ((("左", good),), self.r("why = \" \""), "每一條要有"), ((("左", good),), self.r('why = "a"\nbit = 3'), "每一條要有"),
                 ((("左", good),), self.r('why = "a"\nbits = "1-"'.replace("1-", "a")), "看不懂"),
                 ((("左", good),), self.r('why = "a"').replace("toggle", "branch"), "kind 要是")]
        for sets, reasons, message in cases:
            with self.subTest(message=message, reasons=reasons):
                rc, out = self.run_tool(*sets, reasons=reasons)
                self.assertEqual(rc, 2, out)
                self.assertIn(message, out)
                self.assertNotIn("Traceback", out)

    @staticmethod
    def r(rest):
        return f'[[never]]\nkind = "toggle"\nname = "x"\n{rest}\n'


class Repository(unittest.TestCase):
    def test_the_checked_in_reasons_load(self):
        self.assertGreater(len(cov.load_reasons(ROOT / "spec" / "rtl_coverage.toml")), 20)


if __name__ == "__main__":
    unittest.main()
