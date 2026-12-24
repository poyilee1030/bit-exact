"""scripts/pipeline_cases.py 的測試（Step 31）：手畫的數字改一格，一定要被抓到。"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import pipeline_cases as pc  # noqa: E402


class Repository(unittest.TestCase):
    def test_the_checked_in_cases_match_the_formula_and_the_spec(self):
        r = subprocess.run([sys.executable, str(ROOT / "scripts" / "pipeline_cases.py")], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr)

    def test_every_rule_of_the_spec_is_used(self):
        """規格第 4 節的每一種停頓都至少有一個例子；forwarding 開、關都有。"""
        cases = pc.load()
        for cause in pc.CAUSES:
            self.assertTrue(any(c.causes[cause] for c in cases), cause)
        self.assertEqual({c.forwarding for c in cases}, {"on", "off", "any"})
        self.assertTrue(any(r.trap for c in cases for r in c.rows))


class Tool(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.d = Path(d.name)
        self.text = pc.CASES.read_text(encoding="utf-8")
        (self.d / "spec.md").write_text(pc.SPEC.read_text(encoding="utf-8"), encoding="utf-8")

    def run_with(self, text, *args):
        (self.d / "c.txt").write_text(text, encoding="utf-8")
        r = subprocess.run([sys.executable, str(ROOT / "scripts" / "pipeline_cases.py"), "--cases", str(self.d / "c.txt"),
                            "--spec", str(self.d / "spec.md"), *args], capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    def change(self, old, new):
        self.assertIn(old, self.text)
        return self.run_with(self.text.replace(old, new, 1))

    def test_one_wrong_cycle_is_found(self):
        rc, out = self.change("004081b3 2 3 5 6 7 add x3, x1, x4", "004081b3 2 3 4 5 6 add x3, x1, x4")
        self.assertEqual(rc, 1)
        self.assertIn("load_use：add x3, x1, x4：手畫的是 (2, 3, 4, 5, 6)，公式算的是 (2, 3, 5, 6, 7)", out)

    def test_wrong_instruction_word(self):
        rc, out = self.change("000101b7 4 5 6 7 8 lui x3, 0x10", "000111b7 4 5 6 7 8 lui x3, 0x10")
        self.assertEqual(rc, 1)
        self.assertIn("組譯器說 000101b7", out)

    def test_wrong_reason(self):
        rc, out = self.change("total 9 = 3 + 4 + data 0 + control 2", "total 9 = 3 + 4 + data 1 + control 1")
        self.assertEqual(rc, 1)
        self.assertIn("jump_hides_dependency：總週期、退休、原因", out)

    def test_the_drawing_in_the_spec_must_follow(self):
        rc, out = self.change("note 誰都不等誰", "note 沒有人等")
        self.assertEqual(rc, 1)
        self.assertIn("--write", out)
        self.assertEqual(self.run_with(self.text.replace("note 誰都不等誰", "note 沒有人等", 1), "--write")[0], 0)
        self.assertIn("沒有人等", (self.d / "spec.md").read_text(encoding="utf-8"))

    def test_unreadable(self):
        for old, new in (("forwarding=off", "forwarding=maybe"), ("total 8 = 4", "total 8 : 4"), ("1 2 3 4 5 addi x1", "1 2 3 4 addi x1")):
            rc, out = self.change(old, new)
            self.assertEqual(rc, 2, out)
            self.assertNotIn("Traceback", out)
        self.assertEqual(self.run_with("# 空的\n")[0], 2)


if __name__ == "__main__":
    unittest.main()
