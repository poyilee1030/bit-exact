"""scripts/report_cpi.py 的測試（Step 34）：讀那兩行、拆成幾塊、加不起來要說。"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import report_cpi  # noqa: E402

GOOD = ("PASS     a.elf（10 步）\nPIPELINE 週期 19 = 退休 10 + 4 + 資料 1 + 控制 2 + 排空 0 + 多週期 2，CPI 1.900\n"
        "PREDICT  跳躍 4：猜錯 1、方向對但目標晚一級 0\n")


class Report(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(report_cpi.parse(GOOD), (19, 10, [1, 2, 0, 2], 4, 1))
        for text in ("", GOOD.replace("PREDICT", "X"), GOOD.replace("退休 10", "退休 0")):
            with self.assertRaises(report_cpi.Bad):
                report_cpi.parse(text)

    def test_parts_and_hit_rate(self):
        lines, wrong = report_cpi.table("a", [("BHT", report_cpi.parse(GOOD))])
        self.assertEqual(wrong, [])
        self.assertEqual(lines[1].split(), ["BHT", "1.900", "0.100", "0.200", "0.000", "0.200", "0.400", "75.0%"])

    def test_missing_cycles_are_reported(self):
        _, wrong = report_cpi.table("a", [("BHT", report_cpi.parse(GOOD.replace("資料 1", "資料 0")))])
        self.assertEqual(len(wrong), 1)

    def run_with(self, script):
        with tempfile.TemporaryDirectory() as d:
            fake = Path(d) / "bitexact"
            fake.write_text("#!/bin/sh\n" + script)
            fake.chmod(0o755)
            r = subprocess.run([sys.executable, str(ROOT / "scripts/report_cpi.py"), "--bitexact", str(fake), "a.elf"],
                               capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    def test_command(self):
        say = f"cat >&2 <<'E'\n{GOOD}E\n"
        rc, out = self.run_with(say)
        self.assertEqual(rc, 0, out)
        for label in ("不預測", "BHT ", "BHT+BTB"):
            self.assertIn(label, out)
        self.assertEqual(self.run_with(say.replace("控制 2", "控制 9"))[0], 1)
        rc, out = self.run_with("echo 'TIMEOUT a.elf' >&2; exit 1\n")
        self.assertEqual(rc, 2)
        self.assertIn("TIMEOUT", out)


if __name__ == "__main__":
    unittest.main()
