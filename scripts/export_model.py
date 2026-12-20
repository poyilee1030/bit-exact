#!/usr/bin/env python3
"""scripts/export_model.py — 把浮點的小 CNN 量化成 int8，寫出 models/tiny_cnn.bin 與 models/test_inputs.bin。

用法：scripts/export_model.py [--float models/tiny_cnn_float.npz] [--outdir models] [--check]

訓練後量化（post-training quantization）：
  - 輸入：scale 1/255、zp −128（digits.to_int8）。
  - 每一層輸出的範圍：浮點模型跑一遍訓練集，取最小、最大值（取 3 位有效數字，
    浮點在不同機器上差最後幾位時，量化參數還是一樣）。ReLU 之後的輸出只有 ≥ 0：scale = 最大值 / 255、zp = −128；
    其他（depthwise、全連接的輸出）：scale = (最大 − 最小) / 255，zp 讓 0 剛好落在格點上。
  - 權重：每個輸出通道各一個 scale，對稱：s_w = max|w| / 127，q = round(w / s_w)，範圍 −127..127（規格 7.1）。
  - bias：round(b / (s_in × s_w))，int32。
  - 乘數：M = s_in × s_w / s_out，交給 quantize_multiplier（規格 4）變成 (m, s)。
  - 池化：輸出的 scale、zp 和輸入相同（規格 8.1）。
--check：重新產生、和現有的檔案逐位元組比較，不寫檔；相同結束碼 0，不同 1。
"""
import argparse
import math
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / "golden"))
import digits  # noqa: E402
import model as golden  # noqa: E402
import quant  # noqa: E402
import train_tiny_cnn as net  # noqa: E402

ROOT = HERE.parent


def rnd(x):
    """.5 遠離 0 的四捨五入（NumPy 的 round 是 .5 取偶數）。"""
    x = np.asarray(x, dtype=np.float64)
    return (np.sign(x) * np.floor(np.abs(x) + 0.5)).astype(np.int64)


def sig3(v):
    """取 3 位有效數字。"""
    if v == 0:
        return 0.0
    e = math.floor(math.log10(abs(v))) - 2
    return float(round(v / 10**e) * 10**e)


def relu_range(a):
    hi = sig3(float(a.max()))
    if not hi > 0:
        raise ValueError("ReLU 之後的範圍是 0（這一層的輸出全是 0）：scale 會是 0，沒辦法量化")
    return hi / 255.0, -128


def full_range(z):
    lo, hi = min(sig3(float(z.min())), 0.0), max(sig3(float(z.max())), 0.0)  # 範圍要含 0，0 才能精確表示
    if not hi > lo:
        raise ValueError("這一層輸出的範圍是 0：scale 會是 0，沒辦法量化")
    scale = (hi - lo) / 255.0
    zp = int(np.clip(rnd(-128 - lo / scale), -128, 127))
    return scale, zp


def per_channel(w, axis):
    """每個輸出通道（conv、全連接是第 0 軸，depthwise 是最後一軸）一個 scale。回傳 (int8 權重, 每通道 scale)。"""
    moved = np.moveaxis(w, axis, 0)
    mx = np.abs(moved.reshape(moved.shape[0], -1)).max(axis=1)
    s_w = np.where(mx > 0, mx / 127.0, 1.0)
    shape = [1] * w.ndim
    shape[axis] = -1
    q = np.clip(rnd(w / s_w.reshape(shape)), -127, 127)
    return q, s_w


def finish(q, s_w, b, s_in, s_out):
    bias = rnd(b / (s_in * s_w))
    if bias.min() < -(2**31) or bias.max() > 2**31 - 1:
        raise ValueError("bias 換算成 int32 之後超出範圍（這個通道的權重太小、bias 太大）")
    ms = [quant.quantize_multiplier(float(s_in * sw / s_out)) for sw in s_w]
    return {"weights": q, "bias": bias.tolist(), "m": [m for m, _ in ms], "s": [s for _, s in ms]}


def build(p, xtr_float):
    _, k = net.forward(p, xtr_float, keep=True)
    s_in, zp_in = 1.0 / 255.0, -128
    s1, z1 = relu_range(k["a1"])
    s2, z2 = full_range(k["z2"])
    s3, z3 = relu_range(k["a3"])
    logits = net.forward(p, xtr_float)
    s4, z4 = full_range(logits)
    full = (-128, 127)
    L = []
    q, sw = per_channel(p["w1"], 0)
    L.append(dict(type="conv2d", stride=(1, 1), padding="same", act=(z1, 127), out_zp=z1, out_scale=s1,
                  **finish(q, sw, p["b1"], s_in, s1)))
    L.append(dict(type="max_pool", filter=(2, 2), stride=(2, 2), padding="valid", act=full))
    q, sw = per_channel(p["w2"], 3)
    L.append(dict(type="depthwise_conv2d", depth_multiplier=1, stride=(1, 1), padding="same", act=full,
                  out_zp=z2, out_scale=s2, **finish(q, sw, p["b2"], s1, s2)))
    L.append(dict(type="relu"))
    q, sw = per_channel(p["w3"], 0)
    L.append(dict(type="conv2d", stride=(1, 1), padding="valid", act=(z3, 127), out_zp=z3, out_scale=s3,
                  **finish(q, sw, p["b3"], s2, s3)))
    L.append(dict(type="avg_pool", filter=(2, 2), stride=(2, 2), padding="valid", act=full))
    q, sw = per_channel(p["w4"], 0)
    L.append(dict(type="fully_connected", act=full, out_zp=z4, out_scale=s4, **finish(q, sw, p["b4"], s3, s4)))
    return {"input_shape": (8, 8, 1), "input_scale": s_in, "input_zp": zp_in, "layers": L}


def main():
    ap = argparse.ArgumentParser(description="量化小 CNN，寫出模型檔與測試影像")
    ap.add_argument("--float", default=str(ROOT / "models" / "tiny_cnn_float.npz"))
    ap.add_argument("--outdir", default=str(ROOT / "models"))
    ap.add_argument("--check", action="store_true", help="只比較，不寫檔")
    args = ap.parse_args()
    p = dict(np.load(args.float))
    xtr, _, xte, yte = digits.load()
    m = build(p, digits.to_float(xtr))
    files = {"tiny_cnn.bin": golden.pack_model(m), "test_inputs.bin": golden.pack_images(digits.to_int8(xte), yte)}

    float_right = int((net.forward(p, digits.to_float(xte)).argmax(1) == yte).sum())
    q_out = golden.run_model(golden.parse_model(files["tiny_cnn.bin"]), digits.to_int8(xte))[-1][0]
    q_right = int((q_out.reshape(len(yte), -1).argmax(1) == yte).sum())
    print(f"測試集 {len(yte)} 張：浮點答對 {float_right}、int8 答對 {q_right}")

    out = Path(args.outdir)
    if args.check:
        stale = [n for n, b in files.items() if not (out / n).is_file() or (out / n).read_bytes() != b]
        for n in stale:
            print(f"export_model：{out / n} 和重新產生的不同", file=sys.stderr)
        if not stale:
            print("export_model：模型檔與測試影像和重新產生的完全相同")
        return 1 if stale else 0
    for n, b in files.items():
        (out / n).write_bytes(b)
        print(f"寫到 {out / n}（{len(b)} 位元組）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
