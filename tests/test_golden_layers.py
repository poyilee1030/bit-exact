#!/usr/bin/env python3
"""tests/test_golden_layers.py — 池化、ReLU、全連接的 NumPy 參考實作（scripts/golden/layers.py）。

期待值和 test/test_layers.cpp 一樣，照 docs/quant-spec.md 第 8 節手算。
結束碼：0 = 全過、1 = 有失敗。
"""
import sys
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "scripts" / "golden"))
import layers  # noqa: E402


def q(shape, values):
    return np.array(values, dtype=np.int64).reshape(shape)


class MaxPool(unittest.TestCase):
    def test_two_by_two(self):
        out = layers.max_pool(q((1, 2, 4, 1), [1, -5, 3, 7, 2, 0, -8, -9]), 2, 2, 2, 2, "valid")
        self.assertEqual(out[0, 0, :, 0].tolist(), [2, 7])

    def test_padding_is_not_part_of_the_window(self):
        out = layers.max_pool(np.full((1, 2, 2, 1), -100), 3, 3, 1, 1, "same")
        self.assertTrue((out == -100).all())

    def test_activation_range(self):
        out = layers.max_pool(q((1, 2, 2, 1), [-50, -60, -70, -80]), 2, 2, 2, 2, "valid", act_min=-10)
        self.assertEqual(out[0, 0, 0, 0], -10)


class AvgPool(unittest.TestCase):
    def test_rounds_half_away_from_zero(self):
        for vals, want in (([1, 1, 0, 0], 1), ([-1, -1, 0, 0], -1), ([3, 3, 0, 0], 2), ([-3, -3, 0, 0], -2),
                           ([1, 0, 0, 0], 0)):
            self.assertEqual(layers.avg_pool(q((1, 2, 2, 1), vals), 2, 2, 2, 2, "valid")[0, 0, 0, 0], want, vals)

    def test_edge_windows_divide_by_their_own_count(self):
        x = np.zeros((1, 3, 3, 1), dtype=np.int64)
        x[0, 0, 0, 0] = 8
        out = layers.avg_pool(x, 3, 3, 1, 1, "same")
        self.assertEqual([out[0, 0, 0, 0], out[0, 1, 1, 0], out[0, 0, 1, 0], out[0, 2, 2, 0]], [2, 1, 1, 0])


class Relu(unittest.TestCase):
    def test_clamps_at_the_zero_point(self):
        self.assertEqual(layers.relu(q((1, 1, 1, 5), [-128, -11, -10, -9, 127]), -10)[0, 0, 0].tolist(),
                         [-10, -10, -10, -9, 127])


class FullyConnected(unittest.TestCase):
    def test_flattens_in_nhwc_order(self):
        x = q((1, 1, 2, 2), [1, 2, 3, 4])
        w = q((2, 4), [1, 10, 100, 0, 0, 0, 0, 1])
        out, acc = layers.fully_connected(x, w, np.array([-10, 0]), 1, 0, [2**30, 2**30], [0, 0])
        self.assertEqual(acc[0, 0, 0].tolist(), [200, 3])
        self.assertEqual(out[0, 0, 0].tolist(), [100, 2])

    def test_rejects_bad_weights(self):
        with self.assertRaises(ValueError):
            layers.fully_connected(q((1, 1, 1, 2), [1, 2]), q((1, 2), [-128, 1]), None, 0, 0, [2**30], [0])
        with self.assertRaises(ValueError):
            layers.fully_connected(q((1, 1, 1, 2), [1, 2]), q((1, 3), [1, 1, 1]), None, 0, 0, [2**30], [0])


if __name__ == "__main__":
    unittest.main(verbosity=1)
