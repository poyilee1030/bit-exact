#!/usr/bin/env python3
"""scripts/compare_tensors.py — 比較兩份張量傾印，指出第一個不同的座標（Step 12）。

用法：scripts/compare_tensors.py <甲.npz> <乙.npz>

每份 .npz 要有 out（NHWC 的輸出，例如 int8），可以有 acc（同形狀的 int32 累加器）。
不同時印出第一個不同的 (n, y, x, c)、兩邊的輸出，有 acc 時也印兩邊的累加器：
累加器就不同是累加錯（例如 padding），累加器相同、輸出不同是再量化錯。
Step 13 端到端時，C++ 與 NumPy 每一層的輸出都傾印成這種檔案再比。
結束碼：0 = 相同、1 = 不同（含形狀不同）、2 = 用法錯誤或讀不到。
"""
import sys

import numpy as np


def load(path):
    try:
        z = np.load(path)
    except (OSError, ValueError) as e:
        print(f"讀不到 {path}：{e}", file=sys.stderr)
        sys.exit(2)
    if "out" not in z:
        print(f"{path} 裡沒有 out", file=sys.stderr)
        sys.exit(2)
    return z["out"], (z["acc"] if "acc" in z else None)


def coord(shape, flat):
    n, y, x, c = np.unravel_index(flat, shape)
    return f"(n={n}, y={y}, x={x}, c={c})"


def main(argv):
    if len(argv) != 3:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    out_a, acc_a = load(argv[1])
    out_b, acc_b = load(argv[2])
    if out_a.shape != out_b.shape:
        print(f"DIFF  形狀不同：{out_a.shape} 與 {out_b.shape}")
        return 1
    diff = out_a.astype(np.int64) != out_b.astype(np.int64)
    has_acc = acc_a is not None and acc_b is not None and acc_a.shape == out_a.shape == acc_b.shape
    if has_acc:
        diff |= acc_a.astype(np.int64) != acc_b.astype(np.int64)
    count = int(diff.sum())
    if count == 0:
        print(f"SAME  {out_a.size} 個值相同（形狀 {out_a.shape}）")
        return 0
    first = int(np.flatnonzero(diff.ravel())[0])
    shape4 = out_a.shape if out_a.ndim == 4 else (1, 1, 1, out_a.size)
    print(f"DIFF  第一個不同：{coord(shape4, first)}")
    print(f"  輸出：{out_a.ravel()[first]}，{out_b.ravel()[first]}")
    if has_acc:
        print(f"  累加器：{acc_a.ravel()[first]}，{acc_b.ravel()[first]}")
    print(f"  共 {count} 個值不同（{out_a.size} 個中）")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
