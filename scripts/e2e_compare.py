#!/usr/bin/env python3
"""scripts/e2e_compare.py — 把 bitexact npu-run --dump 的逐層傾印和 NumPy 參考實作逐張、逐層比對。

用法：scripts/e2e_compare.py <模型.bin> <影像.bin> <傾印.bin> [--count N]

NumPy 端（scripts/golden/model.py）自己讀模型檔、自己跑每一層，和 C++ 不共用程式碼。
每一層比輸出（int8），有累加器的層（卷積、全連接）也比累加器（int32）：輸出相同但累加器不同，
代表 requantize 之前就錯了，只是剛好被捨入或夾住蓋掉。

全部相同時印一行總結和兩邊的分類結果；有不同時印出第一個不同的影像、層、座標與兩邊的值，
再印每一層有幾張不同：第一個「不同張數 > 0」的層，就是要找的那一層。
結束碼：0 = 全部相同；1 = 有不同；2 = 檔案讀不了或格式不對。
"""
import argparse
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent / "golden"))
import model as golden  # noqa: E402


def first_diff(a, b):
    idx = np.argwhere(a != b)
    return tuple(int(v) for v in idx[0]) if len(idx) else None


def compare(m, labels, images, dump, n):
    """逐張、逐層比對傾印與 NumPy（scripts/locate_failure.py 也用）。
    回傳 (first, differ, right_cpp, right_ref)：first 是第一個不同的 (影像, 層, 種類, 座標, C++ 輸出, C++ 累加器,
    NumPy 輸出, NumPy 累加器)，全部相同時是 None；differ 是每一層有幾張不同。NumPy 跑不了時丟 ValueError。"""
    nl = len(m["layers"])
    differ = [0] * nl  # 每一層有幾張不同
    first = None
    right_cpp = right_ref = 0
    for i in range(n):
        try:
            ref = golden.run_model(m, images[i:i + 1])
        except (ValueError, OverflowError) as e:
            raise ValueError(f"NumPy 跑影像 {i} 失敗：{e}") from e
        for k, ((c_out, c_acc), (r_out, r_acc)) in enumerate(zip(dump[i], ref)):
            if c_out.shape != r_out.shape or (c_acc is None) != (r_acc is None):
                where, kind = None, "形狀或有沒有累加器"
            else:
                where = first_diff(c_out, r_out)
                kind = "輸出"
                if where is None and c_acc is not None:
                    where, kind = first_diff(c_acc, r_acc), "累加器"
                if where is None:
                    continue
            differ[k] += 1
            if first is None:
                first = (i, k, kind, where, c_out, c_acc, r_out, r_acc)
        right_cpp += int(np.argmax(dump[i][-1][0].reshape(-1)) == labels[i])
        right_ref += int(np.argmax(ref[-1][0].reshape(-1)) == labels[i])
    return first, differ, right_cpp, right_ref


def main():
    ap = argparse.ArgumentParser(description="C++ 逐層傾印 vs NumPy 參考實作")
    ap.add_argument("model")
    ap.add_argument("images")
    ap.add_argument("dump")
    ap.add_argument("--count", type=int, help="只比影像檔的前 N 張（要和 npu-run --count 相同）")
    args = ap.parse_args()
    try:
        m = golden.parse_model(Path(args.model).read_bytes())
        labels, images = golden.parse_images(Path(args.images).read_bytes())
        dump = golden.parse_dump(Path(args.dump).read_bytes())
    except (OSError, ValueError) as e:
        print(f"e2e_compare：{e}", file=sys.stderr)
        return 2
    n = len(images) if args.count is None else args.count
    if not 1 <= n <= len(images):
        print(f"e2e_compare：--count 要在 1 到影像檔的張數 {len(images)} 之間", file=sys.stderr)
        return 2
    if len(dump) != n:
        print(f"e2e_compare：傾印有 {len(dump)} 張，但要比的張數是 {n}", file=sys.stderr)
        return 2
    nl = len(m["layers"])
    if any(len(per) != nl for per in dump):
        print(f"e2e_compare：傾印的層數和模型的 {nl} 層不同", file=sys.stderr)
        return 2

    try:
        first, differ, right_cpp, right_ref = compare(m, labels, images, dump, n)
    except (ValueError, OverflowError) as e:
        print(f"e2e_compare：{e}", file=sys.stderr)
        return 2

    if first is None:
        print(f"e2e_compare：{n} 張 × {nl} 層全部相同（輸出與累加器）")
        print(f"分類：C++ 答對 {right_cpp}/{n}，NumPy 答對 {right_ref}/{n}")
        return 0

    i, k, kind, where, c_out, c_acc, r_out, r_acc = first
    name = m["layers"][k]["type"]
    print(f"第一個不同：影像 {i}（答案 {labels[i]}）第 {k} 層 {name} 的{kind}")
    if where is None:
        print(f"  C++ 形狀 {c_out.shape}、NumPy 形狀 {r_out.shape}")
    else:
        line = f"  座標 {where}：C++ 輸出 {int(c_out[where])}"
        line += f"、累加器 {int(c_acc[where])}" if c_acc is not None else ""
        line += f"；NumPy 輸出 {int(r_out[where])}"
        line += f"、累加器 {int(r_acc[where])}" if r_acc is not None else ""
        print(line)
    print("每一層有幾張不同：")
    for k2, L in enumerate(m["layers"]):
        print(f"  第 {k2} 層 {L['type']:<17} {differ[k2]}/{n}")
    print(f"分類：C++ 答對 {right_cpp}/{n}，NumPy 答對 {right_ref}/{n}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
