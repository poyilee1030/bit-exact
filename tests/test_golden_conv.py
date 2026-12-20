#!/usr/bin/env python3
"""tests/test_golden_conv.py — 卷積的 NumPy 參考實作（scripts/golden/conv.py）本身的測試。

期待值和 test/test_conv2d.cpp、test/test_depthwise.cpp 一樣，都照 docs/quant-spec.md 第 7 節手算。
結束碼：0 = 全過、1 = 有失敗。
"""
import subprocess
import sys
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "scripts" / "golden"))
import conv  # noqa: E402

HALF = 2**30


def q(shape, values):
    return np.array(values, dtype=np.int64).reshape(shape)


def per_channel(c, m=HALF, s=0):
    return np.full(c, m, dtype=np.int64), np.full(c, s, dtype=np.int64)


class OutputSize(unittest.TestCase):
    def test_formula(self):
        self.assertEqual(conv.output_size(7, 3, 2, "valid"), 3)
        self.assertEqual(conv.output_size(7, 3, 2, "same"), 4)
        self.assertEqual(conv.padding_before(7, 3, 2, "same"), 1)
        self.assertEqual(conv.output_size(6, 3, 2, "same"), 3)
        self.assertEqual(conv.padding_before(6, 3, 2, "same"), 0)
        self.assertEqual(conv.output_size(4, 5, 1, "same"), 4)
        self.assertEqual(conv.padding_before(4, 5, 1, "same"), 2)


class Conv2d(unittest.TestCase):
    def test_hand_worked_3x3(self):
        x = q((1, 3, 3, 1), range(1, 10))
        w = np.ones((1, 3, 3, 1), dtype=np.int64)
        w[0, 1, 1, 0] = 2
        m, s = per_channel(1)
        out, acc = conv.conv2d(x, w, np.array([40]), 1, 1, "valid", -1, 3, m, s)
        self.assertEqual(acc.tolist(), [[[[100]]]])
        self.assertEqual(out.tolist(), [[[[53]]]])

    def test_padding_contributes_the_zero_point(self):
        x = np.full((1, 3, 3, 1), 10, dtype=np.int64)
        w = np.ones((1, 3, 3, 1), dtype=np.int64)
        m, s = per_channel(1)
        out, acc = conv.conv2d(x, w, None, 1, 1, "same", 5, 0, m, s)
        self.assertEqual(acc[0, :, :, 0].tolist(), [[20, 30, 20], [30, 45, 30], [20, 30, 20]])
        self.assertEqual(out[0, 1, 1, 0], 23)

    def test_stride_two(self):
        x = q((1, 1, 5, 1), [1, 2, 3, 4, 5])
        w = q((1, 1, 1, 1), [2])
        m, s = per_channel(1)
        out, _ = conv.conv2d(x, w, None, 1, 2, "valid", 0, 0, m, s)
        self.assertEqual(out[0, 0, :, 0].tolist(), [1, 3, 5])

    def test_accumulator_overflow_is_an_error(self):
        m, s = per_channel(1)
        with self.assertRaises(OverflowError):
            conv.conv2d(q((1, 1, 1, 1), [127]), q((1, 1, 1, 1), [127]), np.array([2**31 - 1 - 100]),
                        1, 1, "valid", -128, 0, m, s)


class Preconditions(unittest.TestCase):
    def test_rejects_inconsistent_arguments(self):
        m, s = per_channel(1)
        x = np.zeros((1, 3, 3, 2), dtype=np.int64)
        with self.assertRaises(ValueError):  # 輸入通道數不同
            conv.conv2d(x, np.zeros((1, 3, 3, 1)), None, 1, 1, "valid", 0, 0, m, s)
        with self.assertRaises(ValueError):  # stride 0
            conv.conv2d(x, np.zeros((1, 3, 3, 2)), None, 0, 1, "valid", 0, 0, m, s)
        with self.assertRaises(ValueError):  # zero point 超出 int8
            conv.conv2d(x, np.zeros((1, 3, 3, 2)), None, 1, 1, "valid", 200, 0, m, s)
        with self.assertRaises(ValueError):  # 權重 -128（規格：對稱）
            conv.conv2d(x, np.full((1, 3, 3, 2), -128), None, 1, 1, "valid", 0, 0, m, s)
        m2, s2 = per_channel(3)
        with self.assertRaises(ValueError):  # depthwise：C_out ≠ C_in × M
            conv.depthwise_conv2d(x, np.zeros((1, 3, 3, 3)), None, 1, 1, "valid", 1, 0, 0, m2, s2)


class Depthwise(unittest.TestCase):
    def test_channels_stay_separate(self):
        x = np.zeros((1, 1, 2, 2), dtype=np.int64)
        x[0, 0, :, 0] = [1, 2]
        x[0, 0, :, 1] = [10, 20]
        w = np.zeros((1, 1, 2, 2), dtype=np.int64)
        w[0, 0, :, 0] = [1, 1]
        w[0, 0, :, 1] = [2, 3]
        m, s = per_channel(2, HALF, 1)
        out, _ = conv.depthwise_conv2d(x, w, None, 1, 1, "valid", 1, 0, 0, m, s)
        self.assertEqual(out[0, 0, 0].tolist(), [3, 80])

    def test_depth_multiplier_order(self):
        x = q((1, 1, 1, 2), [1, 2])
        w = q((1, 1, 1, 6), [1, 2, 3, 4, 5, 6])
        m, s = per_channel(6, HALF, 1)
        out, _ = conv.depthwise_conv2d(x, w, None, 1, 1, "valid", 3, 0, 0, m, s)
        self.assertEqual(out[0, 0, 0].tolist(), [1, 2, 3, 8, 10, 12])

    def test_padding_contributes_the_zero_point(self):
        x = np.full((1, 2, 2, 1), 7, dtype=np.int64)
        w = np.ones((1, 3, 3, 1), dtype=np.int64)
        m, s = per_channel(1, HALF, 1)
        _, acc = conv.depthwise_conv2d(x, w, None, 1, 1, "same", 1, 7, 0, m, s)
        self.assertTrue((acc == 0).all())


class Vectors(unittest.TestCase):
    """gen_conv_vectors.py --check：入庫的向量檔要和現在的參考實作重新產生的逐位元組相同。"""

    def test_committed_vectors_are_up_to_date(self):
        root = Path(__file__).resolve().parent.parent
        r = subprocess.run([sys.executable, str(root / "scripts" / "gen_conv_vectors.py"), "--check",
                            str(root / "test" / "vectors")], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=1)
