#!/usr/bin/env python3
"""tests/test_report_npu.py — scripts/report_npu.py 的公式要算出規格裡手算的數字（docs/npu-spec.md 9.1、9.2）。

C++ 和這份公式各自照規格寫；這裡先確定公式本身和規格的手算例子相同，tests/test_e2e_cycle.sh 再拿它和 C++ 比。
結束碼：0 = 全過、1 = 有失敗。
"""
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "scripts" / "golden"))
import model as golden  # noqa: E402
import report_npu  # noqa: E402

TINY = golden.parse_model((ROOT / "models" / "tiny_cnn.bin").read_bytes())


class SpecExamples(unittest.TestCase):
    def test_example_c_fits_in_one_tile(self):
        rows = report_npu.model_costs(TINY, (8192, 8192, 8192, 256), 8)
        self.assertEqual([c["total"] for _, c in rows], [388, 201, 848, 101, 255, 129, 531])
        self.assertEqual([c["compute"] for _, c in rows], [236, 64, 736, 16, 108, 32, 370])
        self.assertEqual(sum(c["bytes"] for _, c in rows), 4190)
        self.assertTrue(all(c["tiles"] == 1 for _, c in rows))

    def test_example_d_two_bands(self):
        (_, c0), *_ = report_npu.model_costs(TINY, (8192, 256, 256, 256), 8)
        self.assertEqual((c0["tiles"], c0["compute"], c0["transfer"], c0["wait"], c0["total"], c0["bytes"]),
                         (2, 280, 102, 84, 466, 812))

    def test_too_large(self):
        rows = report_npu.model_costs(TINY, (64, 64, 64, 256), 8)
        self.assertIsNone(rows[6][1])  # 全連接：1 個通道的權重 64 + 12 > 64

    def test_smaller_buffers_never_cost_less(self):
        totals = [sum(c["total"] for _, c in report_npu.model_costs(TINY, (s, s, s, 256), 8)) for s in (8192, 256, 128)]
        self.assertEqual(totals, sorted(totals))
        self.assertLess(totals[0], totals[-1])


class Usage(unittest.TestCase):
    def test_bitexact_only_with_default_hardware(self):
        # bitexact 的 N 與累加器列數是固定的（8、256）；公式用別的值去比，只會報出假的不同。
        for extra in (["--n", "4"], ["--acc-rows", "64"]):
            r = subprocess.run([sys.executable, str(ROOT / "scripts" / "report_npu.py"), str(ROOT / "models" / "tiny_cnn.bin"),
                                "--bitexact", "/nonexistent/bitexact", "--images", "x.bin", *extra],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 2, r.stderr)
            self.assertIn("只能用預設", r.stderr)


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False).result.wasSuccessful() else 1)
