#!/usr/bin/env python3
"""tests/test_export_model.py — 量化腳本（scripts/export_model.py）遇到退化的情形時，要說清楚而不是當掉。

重新訓練出來的模型可能有一層的輸出全是 0（範圍是 0，scale 會是 0），或某個通道的 bias 換算之後超出 int32。
結束碼：0 = 全過、1 = 有失敗。
"""
import sys
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "scripts"))
import export_model  # noqa: E402


class Degenerate(unittest.TestCase):
    def test_all_zero_range(self):
        for f in (export_model.relu_range, export_model.full_range):
            with self.assertRaises(ValueError) as e:
                f(np.zeros((3, 4)))
            self.assertIn("範圍", str(e.exception))

    def test_bias_outside_int32(self):
        q, s_w = export_model.per_channel(np.array([[1e-6, 0.0]]), 0)
        with self.assertRaises(ValueError) as e:
            export_model.finish(q, s_w, np.array([1.0]), 1.0 / 255.0, 0.1)
        self.assertIn("bias", str(e.exception))

    def test_normal_layer(self):
        q, s_w = export_model.per_channel(np.array([[0.5, -1.0], [0.25, 0.0]]), 0)
        self.assertEqual(q.tolist(), [[64, -127], [127, 0]])
        out = export_model.finish(q, s_w, np.array([0.1, -0.1]), 0.1, 0.2)
        self.assertEqual(len(out["m"]), 2)


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False).result.wasSuccessful() else 1)
