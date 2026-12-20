"""scripts/digits.py — 手寫數字資料（scikit-learn 內附的 8×8 digits，1797 張）與固定的訓練／測試切分。

load_digits 讀的是 scikit-learn 套件裡附的檔案，不用上網。切分用 splitmix64 洗牌（不用 NumPy 的亂數：
不同版本的 NumPy 給的數列不保證相同），所以任何機器切出來都一樣。
像素是 0–16 的整數；浮點模型看 p / 16，量化模型看 round(p × 255 / 16) − 128（scale 1/255、zp −128）。
"""
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent / "golden"))
from rng import SplitMix64  # noqa: E402

SEED = 0x13D161
N_TEST = 300


def load():
    """回傳 (訓練影像, 訓練答案, 測試影像, 測試答案)；影像是 [N, 8, 8, 1] 的 0–16 整數。"""
    from sklearn.datasets import load_digits  # 只有重新產生模型時才需要 scikit-learn
    d = load_digits()
    images = d.images.astype(np.int64).reshape(-1, 8, 8, 1)
    labels = d.target.astype(np.int64)
    order = list(range(len(labels)))
    rng = SplitMix64(SEED)
    for i in range(len(order) - 1, 0, -1):  # Fisher–Yates
        j = rng.range(0, i)
        order[i], order[j] = order[j], order[i]
    order = np.array(order)
    test, train = order[:N_TEST], order[N_TEST:]
    return images[train], labels[train], images[test], labels[test]


def to_float(images):
    return images.astype(np.float64) / 16.0


def to_int8(images):
    """0–16 → int8：round(p × 255 / 16) − 128，.5 遠離 0（p ≥ 0，所以就是 floor(x + 0.5)）。"""
    return (np.floor(images.astype(np.float64) * 255.0 / 16.0 + 0.5) - 128).astype(np.int64)
