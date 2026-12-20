#!/usr/bin/env python3
"""tests/test_compare_tensors.py — scripts/compare_tensors.py（兩份張量傾印的比對工具）。

結束碼：0 = 全過、1 = 有失敗。
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

TOOL = Path(__file__).resolve().parent.parent / "scripts" / "compare_tensors.py"


def run(*args):
    return subprocess.run([sys.executable, str(TOOL), *map(str, args)], capture_output=True, text=True)


class CompareTensors(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.d = Path(self.dir.name)
        rng = np.random.default_rng(0)
        self.out = rng.integers(-128, 128, size=(1, 4, 5, 3)).astype(np.int8)
        self.acc = rng.integers(-5000, 5000, size=(1, 4, 5, 3)).astype(np.int32)

    def tearDown(self):
        self.dir.cleanup()

    def save(self, name, **arrays):
        p = self.d / name
        np.savez(p, **arrays)
        return p

    def test_same(self):
        a = self.save("a.npz", out=self.out, acc=self.acc)
        b = self.save("b.npz", out=self.out.copy(), acc=self.acc.copy())
        r = run(a, b)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("SAME", r.stdout)
        self.assertIn("60 個值", r.stdout)

    def test_first_difference_with_coordinate_and_accumulator(self):
        out2, acc2 = self.out.copy(), self.acc.copy()
        out2[0, 3, 0, 2] += 1  # NHWC 的 (n=0, y=3, x=0, c=2)
        acc2[0, 3, 0, 2] += 7
        out2[0, 3, 4, 1] -= 1  # 第二個不同：只計數，不印
        a = self.save("a.npz", out=self.out, acc=self.acc)
        b = self.save("b.npz", out=out2, acc=acc2)
        r = run(a, b)
        self.assertEqual(r.returncode, 1)
        self.assertIn("(n=0, y=3, x=0, c=2)", r.stdout)
        self.assertIn(f"累加器：{self.acc[0, 3, 0, 2]}", r.stdout)
        self.assertIn(f"{acc2[0, 3, 0, 2]}", r.stdout)
        self.assertIn("共 2 個值不同", r.stdout)

    def test_accumulator_is_optional(self):
        out2 = self.out.copy()
        out2[0, 0, 0, 0] ^= 1
        r = run(self.save("a.npz", out=self.out), self.save("b.npz", out=out2))
        self.assertEqual(r.returncode, 1)
        self.assertIn("(n=0, y=0, x=0, c=0)", r.stdout)
        self.assertNotIn("累加器", r.stdout)

    def test_shape_mismatch_is_a_difference(self):
        r = run(self.save("a.npz", out=self.out), self.save("b.npz", out=self.out[:, :3]))
        self.assertEqual(r.returncode, 1)
        self.assertIn("形狀不同", r.stdout)

    def test_corrupt_file_is_a_read_error(self):
        bad = self.d / "bad.npz"
        bad.write_bytes(b"PK\x03\x04 this is not a zip")
        r = run(self.save("a.npz", out=self.out), bad)
        self.assertEqual(r.returncode, 2, r.stdout + r.stderr)
        self.assertNotIn("Traceback", r.stderr)

    def test_accumulator_shape_mismatch_is_a_difference(self):
        r = run(self.save("a.npz", out=self.out, acc=self.acc),
                self.save("b.npz", out=self.out, acc=self.acc.ravel()))
        self.assertEqual(r.returncode, 1)
        self.assertIn("累加器的形狀不同", r.stdout)

    def test_accumulator_in_only_one_file_is_mentioned(self):
        r = run(self.save("a.npz", out=self.out, acc=self.acc), self.save("b.npz", out=self.out))
        self.assertEqual(r.returncode, 0)
        self.assertIn("累加器沒有比", r.stdout)

    def test_non_4d_coordinates_use_the_real_shape(self):
        a = self.out[0]  # (4, 5, 3)
        b = a.copy()
        b[2, 1, 0] ^= 1
        r = run(self.save("a.npz", out=a), self.save("b.npz", out=b))
        self.assertEqual(r.returncode, 1)
        self.assertIn("索引 (2, 1, 0)", r.stdout)
        self.assertNotIn("n=", r.stdout)

    def test_usage_and_missing_files(self):
        self.assertEqual(run().returncode, 2)
        self.assertEqual(run(self.d / "nope.npz", self.d / "nope2.npz").returncode, 2)
        a = self.save("a.npz", acc=self.acc)  # 沒有 out
        self.assertEqual(run(a, a).returncode, 2)


if __name__ == "__main__":
    unittest.main(verbosity=1)
