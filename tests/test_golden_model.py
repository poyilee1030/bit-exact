#!/usr/bin/env python3
"""tests/test_golden_model.py — Python 端的模型檔讀寫與整個模型的推論（scripts/golden/model.py）。

小模型和 test/test_model_format.cpp 的一樣：輸入 2×2×1 → conv 1×1（權重 [1, −1]，乘 1）→ maxpool 2×2
→ 全連接（權重 [1, 1]，bias 5）。輸入 {3, −7, 10, 2} 時池化輸出 [10, 7]、全連接輸出 22。
結束碼：0 = 全過、1 = 有失敗。
"""
import struct
import sys
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "scripts" / "golden"))
import model  # noqa: E402

ONE = (1 << 30, 1)  # 乘數 2^30、位移 1：requantize 之後等於 ×1


def tiny():
    return {
        "input_shape": (2, 2, 1), "input_scale": 0.5, "input_zp": 0,
        "layers": [
            {"type": "conv2d", "weights": np.array([1, -1]).reshape(2, 1, 1, 1), "bias": [0, 0],
             "m": [ONE[0]] * 2, "s": [ONE[1]] * 2, "stride": (1, 1), "padding": "valid", "act": (-128, 127),
             "out_zp": 0, "out_scale": 0.5},
            {"type": "max_pool", "filter": (2, 2), "stride": (2, 2), "padding": "valid", "act": (-128, 127)},
            {"type": "fully_connected", "weights": np.array([[1, 1]]), "bias": [5], "m": [ONE[0]], "s": [ONE[1]],
             "act": (-128, 127), "out_zp": 0, "out_scale": 0.5},
        ],
    }


X = np.array([3, -7, 10, 2]).reshape(1, 2, 2, 1)


class Format(unittest.TestCase):
    def test_round_trip(self):
        b = model.pack_model(tiny())
        self.assertEqual(b[:4], b"BXNN")
        self.assertEqual(len(b), 32 + (8 + 44 + 2 * 12 + 2) + (8 + 28) + (8 + 24 + 12 + 2))
        back = model.parse_model(b)
        self.assertEqual(back["input_shape"], (2, 2, 1))
        self.assertEqual([L["type"] for L in back["layers"]], ["conv2d", "max_pool", "fully_connected"])
        self.assertEqual(model.pack_model(back), b)

    def test_rejects_bad_files(self):
        b = model.pack_model(tiny())
        for broken, word in [(b"XXNN" + b[4:], "魔術字"), (b + b"\0", "多餘"), (b[:-1], "截斷")]:
            with self.assertRaises(ValueError) as e:
                model.parse_model(broken)
            self.assertIn(word, str(e.exception))
        bad_size = bytearray(b)
        bad_size[36] += 1  # 第一層的位元組數
        with self.assertRaises(ValueError) as e:
            model.parse_model(bytes(bad_size))
        self.assertIn("位元組數", str(e.exception))


    def test_rejects_out_of_range_numbers_before_using_them(self):
        b = bytearray(model.pack_model(tiny()))
        cases = []
        x = bytearray(b); x[8:12] = struct.pack("<I", 2**32 - 1); cases.append((x, "層數"))
        x = bytearray(b); x[12:16] = struct.pack("<i", -1); cases.append((x, "輸入形狀"))
        x = bytearray(b); x[118:122] = struct.pack("<i", 2**31 - 1); cases.append((x, "1–1024"))  # 池化的 FH
        for broken, word in cases:
            with self.assertRaises(ValueError) as e:
                model.parse_model(bytes(broken))
            self.assertIn(word, str(e.exception))
        bad = model.pack_images(np.zeros((1, 1, 1, 1)), [0])
        bad = bad[:12] + struct.pack("<iii", -1, -1, 1) + bad[24:]
        with self.assertRaises(ValueError) as e:
            model.parse_images(bad)
        self.assertIn("形狀", str(e.exception))


class Run(unittest.TestCase):
    def test_tiny_model(self):
        outs = model.run_model(model.parse_model(model.pack_model(tiny())), X)
        self.assertEqual(len(outs), 3)
        self.assertEqual(outs[0][0][0, :, :, 0].tolist(), [[3, -7], [10, 2]])
        self.assertEqual(outs[0][0][0, :, :, 1].tolist(), [[-3, 7], [-10, -2]])
        self.assertEqual(outs[1][0].reshape(-1).tolist(), [10, 7])
        self.assertIsNone(outs[1][1])  # 池化沒有累加器
        self.assertEqual(outs[2][0].reshape(-1).tolist(), [22])
        self.assertEqual(outs[2][1].reshape(-1).tolist(), [22])

    def test_relu_uses_the_zero_point_of_the_previous_layer(self):
        m = tiny()
        m["layers"][0]["out_zp"] = 3
        m["layers"].insert(1, {"type": "relu"})
        outs = model.run_model(m, X)
        self.assertEqual(outs[1][0].min(), 3)


class Images(unittest.TestCase):
    def test_round_trip(self):
        imgs = np.arange(-8, 8).reshape(2, 2, 2, 2)
        b = model.pack_images(imgs, [4, 9])
        self.assertEqual(len(b), 24 + 2 * (1 + 8))
        labels, back = model.parse_images(b)
        self.assertEqual(labels, [4, 9])
        self.assertTrue((back == imgs).all())


class Dump(unittest.TestCase):
    def test_parse(self):
        b = b"BXDP" + struct.pack("<III", 1, 1, 2)
        b += struct.pack("<iiiiB", 1, 1, 1, 2, 1) + bytes([5, 0xFB]) + struct.pack("<ii", 5, -5)
        b += struct.pack("<iiiiB", 1, 1, 1, 1, 0) + bytes([7])
        d = model.parse_dump(b)
        self.assertEqual(len(d), 1)
        out, acc = d[0][0]
        self.assertEqual(out.shape, (1, 1, 1, 2))
        self.assertEqual(out.reshape(-1).tolist(), [5, -5])
        self.assertEqual(acc.reshape(-1).tolist(), [5, -5])
        self.assertIsNone(d[0][1][1])
        with self.assertRaises(ValueError):
            model.parse_dump(b + b"\0")


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False).result.wasSuccessful() else 1)
