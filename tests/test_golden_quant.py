#!/usr/bin/env python3
"""tests/test_golden_quant.py — NumPy 參考實作（scripts/golden/quant.py）本身的測試。

標準答案也要被測：這裡的期待值和 test/test_requantize.cpp 一樣，都從 docs/quant-spec.md 手算。
兩邊各自寫、各自測，再用 10 萬組向量互相比（test/vectors/requant.bin）。
結束碼：0 = 全過、1 = 有失敗。
"""
import math
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "scripts" / "golden"))
import quant  # noqa: E402

MIN = -(2**31)
MAX = 2**31 - 1
HALF = 2**30


def arr(*v):
    return np.array(v, dtype=np.int64)


class Srdhm(unittest.TestCase):
    def test_rounds_half_toward_plus_infinity(self):
        a = arr(3, -3, 5, -5, 1, -1, 0)
        b = arr(HALF, HALF, HALF, HALF, HALF, HALF, MAX)
        self.assertEqual(quant.srdhm(a, b).tolist(), [2, -1, 3, -2, 1, 0, 0])

    def test_only_min_times_min_saturates(self):
        self.assertEqual(quant.srdhm(arr(MIN, MIN, MAX), arr(MIN, MAX, MAX)).tolist(),
                         [MAX, -2147483647, 2147483646])


class Rdbpot(unittest.TestCase):
    def test_rounds_half_away_from_zero(self):
        x = arr(5, -5, 3, -3, 6, -6, 7, -7, 4, -4)
        e = arr(1, 1, 1, 1, 2, 2, 2, 2, 2, 2)
        self.assertEqual(quant.rdbpot(x, e).tolist(), [3, -3, 2, -2, 2, -2, 2, -2, 1, -1])

    def test_exponent_extremes(self):
        x = arr(12345, -12345, MIN, MAX, -1)
        e = arr(0, 0, 31, 31, 31)
        self.assertEqual(quant.rdbpot(x, e).tolist(), [12345, -12345, -1, 1, 0])


class Mbqm(unittest.TestCase):
    def test_rounds_twice(self):
        x = arr(5, -5, 6, 1000)
        self.assertEqual(quant.mbqm(x, arr(HALF, HALF, HALF, HALF), arr(-1, -1, -1, 0)).tolist(),
                         [2, -1, 2, 500])

    def test_left_shift_and_its_saturation(self):
        x = arr(1000, HALF, -HALF, MAX)
        m = arr(HALF, HALF, HALF, MAX)
        s = arr(1, 2, 2, 30)
        self.assertEqual(quant.mbqm(x, m, s).tolist(), [1000, 1073741824, -1073741824, 2147483646])

    def test_largest_right_shift(self):
        self.assertEqual(quant.mbqm(arr(MAX, MIN, 123456), arr(MAX, MAX, HALF), arr(-31, -31, -31)).tolist(),
                         [1, -1, 0])


class Requantize(unittest.TestCase):
    def test_adds_zero_point_then_saturates(self):
        acc = arr(5, 1000, -1000, 254, 256, -256, -258, MAX, MIN)
        m = arr(HALF, HALF, HALF, HALF, HALF, HALF, HALF, MAX, MAX)
        s = arr(-1, 0, 0, 0, 0, 0, 0, 30, 30)
        zp = arr(10, 0, 0, 0, 0, 0, 0, 127, -128)
        self.assertEqual(quant.requantize(acc, m, s, zp).tolist(),
                         [12, 127, -128, 127, 127, -128, -128, 127, -128])

    def test_activation_range(self):
        self.assertEqual(quant.requantize(arr(-100, 100), arr(HALF, HALF), arr(0, 0), arr(-5, -5),
                                          act_min=-5, act_max=127).tolist(), [-5, 45])


class Preconditions(unittest.TestCase):
    def test_rejects_arguments_outside_the_spec(self):
        with self.assertRaises(ValueError):
            quant.rdbpot(arr(5), arr(32))
        with self.assertRaises(ValueError):
            quant.mbqm(arr(5), arr(HALF), arr(-32))
        with self.assertRaises(ValueError):
            quant.mbqm(arr(5), arr(HALF), arr(31))
        with self.assertRaises(ValueError):
            quant.requantize(arr(5), arr(HALF), arr(0), arr(0), act_min=-128, act_max=255)
        with self.assertRaises(ValueError):
            quant.requantize(arr(5), arr(HALF), arr(0), arr(0), act_min=10, act_max=5)


class QuantizeMultiplier(unittest.TestCase):
    def test_powers_of_two_and_ordinary_values(self):
        cases = {0.0: (0, 0), 0.5: (HALF, 0), 0.25: (HALF, -1), 1.0: (HALF, 1), 0.75: (1610612736, 0)}
        for real, want in cases.items():
            self.assertEqual(quant.quantize_multiplier(real), want, real)

    def test_rounding_and_limits(self):
        self.assertEqual(quant.quantize_multiplier(0.5 + math.ldexp(1.0, -32)), (HALF + 1, 0))
        self.assertEqual(quant.quantize_multiplier(1.0 - math.ldexp(1.0, -40)), (HALF, 1))
        self.assertEqual(quant.quantize_multiplier(math.ldexp(1.0, -32)), (HALF, -31))
        self.assertEqual(quant.quantize_multiplier(math.ldexp(1.0, -40)), (0, 0))

    def test_large_scales_saturate_the_shift(self):
        self.assertEqual(quant.quantize_multiplier(math.ldexp(1.0, 30)), (MAX, 30))
        self.assertEqual(quant.quantize_multiplier(math.ldexp(1.0, 40)), (MAX, 30))
        self.assertEqual(quant.quantize_multiplier(math.ldexp(0.75, 30)), (1610612736, 30))

    def test_rejects_negative_and_non_finite(self):
        for bad in (-0.5, math.inf, math.nan):
            with self.assertRaises(ValueError):
                quant.quantize_multiplier(bad)

    def test_python_round_would_be_wrong_here(self):
        # 提醒自己：內建 round 是銀行家捨入，同一個例子會給 2^30（偶數）
        self.assertEqual(round((0.5 + math.ldexp(1.0, -32)) * 2**31), HALF)


class Vectors(unittest.TestCase):
    """gen_quant_vectors.py --check：入庫的向量檔要和現在的參考實作重新產生的逐位元組相同。"""

    ROOT = Path(__file__).resolve().parent.parent
    GEN = ROOT / "scripts" / "gen_quant_vectors.py"

    def run_gen(self, *args):
        return subprocess.run([sys.executable, str(self.GEN), *args], capture_output=True, text=True)

    def test_committed_vectors_are_up_to_date(self):
        r = self.run_gen("--check", str(self.ROOT / "test" / "vectors"))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_a_changed_byte_is_reported(self):
        with tempfile.TemporaryDirectory() as d:
            for name in ("requant.bin", "qmult.bin"):
                shutil.copy(self.ROOT / "test" / "vectors" / name, d)
            p = Path(d) / "requant.bin"
            data = bytearray(p.read_bytes())
            data[16 + 15 * 7 + 14] ^= 1  # 第 7 筆的最後結果
            p.write_bytes(bytes(data))
            r = self.run_gen("--check", d)
            self.assertEqual(r.returncode, 1)
            self.assertIn("requant.bin", r.stdout)
            self.assertIn("第 7 筆", r.stdout)

    def test_usage_error(self):
        self.assertEqual(self.run_gen().returncode, 2)


if __name__ == "__main__":
    unittest.main(verbosity=1)
