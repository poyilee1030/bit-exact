#!/usr/bin/env python3
"""scripts/train_tiny_cnn.py — 在電腦端用 NumPy 訓練手寫數字的小 CNN，浮點權重存到 models/tiny_cnn_float.npz。

用法：scripts/train_tiny_cnn.py [--out models/tiny_cnn_float.npz] [--epochs 30]

網路（輸入 8×8×1）：
  conv 3×3 1→8 SAME + ReLU → maxpool 2×2 → depthwise 3×3 SAME → ReLU → conv 1×1 8→16 + ReLU
  → avgpool 2×2 → 全連接 64→10
只用 NumPy：前向、反向傳播（im2col）、Adam 都寫在這裡，不需要深度學習框架。
初值與洗牌用 splitmix64；浮點運算在不同機器上可能差最後幾位，所以浮點權重入庫，
量化（scripts/export_model.py）從入庫的浮點權重出發，才可以在任何機器上重新產生同一個模型檔。
"""
import argparse
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent / "golden"))
import digits  # noqa: E402
from rng import SplitMix64  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent


def im2col(x):
    """x：[B, H, W, C] → [B, H, W, 9, C]：每個位置的 3×3 鄰域（SAME：四周補 0）。"""
    b, h, w, c = x.shape
    xp = np.pad(x, ((0, 0), (1, 1), (1, 1), (0, 0)))
    return np.stack([xp[:, dy:dy + h, dx:dx + w, :] for dy in range(3) for dx in range(3)], axis=3)


def col2im(cols):
    """im2col 的反向：[B, H, W, 9, C] 加回 [B, H, W, C]。"""
    b, h, w, _, c = cols.shape
    xp = np.zeros((b, h + 2, w + 2, c))
    k = 0
    for dy in range(3):
        for dx in range(3):
            xp[:, dy:dy + h, dx:dx + w, :] += cols[:, :, :, k, :]
            k += 1
    return xp[:, 1:-1, 1:-1, :]


def forward(p, x, keep=False):
    """回傳 logits；keep=True 時也回傳反向傳播要的中間值。各層的浮點輸出也在 cache 裡（量化時校正範圍用）。"""
    b = x.shape[0]
    c1 = im2col(x)                                                    # [B, 8, 8, 9, 1]
    z1 = np.einsum("bhwkc,okc->bhwo", c1, p["w1"].reshape(8, 9, 1)) + p["b1"]
    a1 = np.maximum(z1, 0)
    r = a1.reshape(b, 4, 2, 4, 2, 8)
    m1 = r.max(axis=(2, 4))                                           # maxpool → [B, 4, 4, 8]
    c2 = im2col(m1)                                                   # [B, 4, 4, 9, 8]
    z2 = np.einsum("bhwkc,kc->bhwc", c2, p["w2"].reshape(9, 8)) + p["b2"]
    a2 = np.maximum(z2, 0)
    z3 = np.einsum("bhwc,oc->bhwo", a2, p["w3"].reshape(16, 8)) + p["b3"]
    a3 = np.maximum(z3, 0)
    m3 = a3.reshape(b, 2, 2, 2, 2, 16).mean(axis=(2, 4))              # avgpool → [B, 2, 2, 16]
    f = m3.reshape(b, 64)
    logits = f @ p["w4"].T + p["b4"]
    if not keep:
        return logits
    return logits, dict(c1=c1, z1=z1, a1=a1, r=r, m1=m1, c2=c2, z2=z2, a2=a2, z3=z3, a3=a3, m3=m3, f=f)


def backward(p, k, logits, y):
    b = logits.shape[0]
    e = np.exp(logits - logits.max(axis=1, keepdims=True))
    prob = e / e.sum(axis=1, keepdims=True)
    loss = -np.log(prob[np.arange(b), y] + 1e-12).mean()
    d = prob
    d[np.arange(b), y] -= 1
    d /= b
    g = {"w4": d.T @ k["f"], "b4": d.sum(0)}
    dm3 = (d @ p["w4"]).reshape(b, 2, 2, 16)
    da3 = np.repeat(np.repeat(dm3, 2, axis=1), 2, axis=2) / 4.0
    dz3 = da3 * (k["z3"] > 0)
    g["w3"] = np.einsum("bhwo,bhwc->oc", dz3, k["a2"]).reshape(16, 1, 1, 8)
    g["b3"] = dz3.sum((0, 1, 2))
    da2 = np.einsum("bhwo,oc->bhwc", dz3, p["w3"].reshape(16, 8))
    dz2 = da2 * (k["z2"] > 0)
    g["w2"] = np.einsum("bhwc,bhwkc->kc", dz2, k["c2"]).reshape(1, 3, 3, 8)
    g["b2"] = dz2.sum((0, 1, 2))
    dm1 = col2im(dz2[:, :, :, None, :] * p["w2"].reshape(9, 8))
    mask = k["r"] == k["m1"][:, :, None, :, None, :]                    # 最大值的位置（同分時都算，影響很小）
    da1 = (mask * dm1[:, :, None, :, None, :]).reshape(b, 8, 8, 8)
    dz1 = da1 * (k["z1"] > 0)
    g["w1"] = np.einsum("bhwo,bhwkc->okc", dz1, k["c1"]).reshape(8, 3, 3, 1)
    g["b1"] = dz1.sum((0, 1, 2))
    return loss, g


def init(rng):
    def normal(shape, fan_in):
        n = int(np.prod(shape))
        vals = []
        while len(vals) < n:  # Box–Muller
            u1, u2 = max(rng.unit(), 1e-300), rng.unit()
            r = math.sqrt(-2.0 * math.log(u1))
            vals += [r * math.cos(2 * math.pi * u2), r * math.sin(2 * math.pi * u2)]
        return np.array(vals[:n]).reshape(shape) * math.sqrt(2.0 / fan_in)
    return {"w1": normal((8, 3, 3, 1), 9), "b1": np.zeros(8),
            "w2": normal((1, 3, 3, 8), 9), "b2": np.zeros(8),
            "w3": normal((16, 1, 1, 8), 8), "b3": np.zeros(16),
            "w4": normal((10, 64), 64), "b4": np.zeros(10)}


def accuracy(p, x, y):
    return float((forward(p, x).argmax(1) == y).mean())


def main():
    ap = argparse.ArgumentParser(description="訓練手寫數字的小 CNN（浮點）")
    ap.add_argument("--out", default=str(ROOT / "models" / "tiny_cnn_float.npz"))
    ap.add_argument("--epochs", type=int, default=30)
    args = ap.parse_args()
    xtr, ytr, xte, yte = digits.load()
    xtr, xte = digits.to_float(xtr), digits.to_float(xte)
    rng = SplitMix64(0x7C17)
    p = init(rng)
    mom = {k: np.zeros_like(v) for k, v in p.items()}
    vel = {k: np.zeros_like(v) for k, v in p.items()}
    lr, beta1, beta2, step = 0.01, 0.9, 0.999, 0
    order = list(range(len(ytr)))
    for epoch in range(args.epochs):
        for i in range(len(order) - 1, 0, -1):
            j = rng.range(0, i)
            order[i], order[j] = order[j], order[i]
        losses = []
        for s in range(0, len(order), 64):
            idx = order[s:s + 64]
            logits, cache = forward(p, xtr[idx], keep=True)
            loss, g = backward(p, cache, logits, ytr[idx])
            losses.append(loss)
            step += 1
            for k in p:  # Adam
                mom[k] = beta1 * mom[k] + (1 - beta1) * g[k]
                vel[k] = beta2 * vel[k] + (1 - beta2) * g[k] ** 2
                mh, vh = mom[k] / (1 - beta1 ** step), vel[k] / (1 - beta2 ** step)
                p[k] -= lr * mh / (np.sqrt(vh) + 1e-8)
        if epoch % 5 == 4 or epoch == args.epochs - 1:
            print(f"epoch {epoch + 1:2d}  loss {np.mean(losses):.4f}  "
                  f"訓練 {accuracy(p, xtr, ytr):.3f}  測試 {accuracy(p, xte, yte):.3f}")
    np.savez(args.out, **p)
    print(f"浮點模型：測試集 {len(yte)} 張答對 {accuracy(p, xte, yte) * len(yte):.0f} 張；寫到 {args.out}")


if __name__ == "__main__":
    main()
