"""scripts/golden/layers.py — 池化、ReLU、全連接的 NumPy 參考實作（Step 13）。

照 docs/quant-spec.md 第 8 節寫，不參考 src/npu/layers.cpp。張量都是 NHWC 的 int64 陣列。
池化用「遮罩」：把輸入四周補上一圈，同時做一張「這一格在不在圖裡」的遮罩，窗口裡只算遮罩為真的點。
（C++ 是逐點判斷座標在不在圖裡；做法不同，結果要相同。）
"""
import numpy as np

import conv
import quant


def _check_act(act_min, act_max):
    if not -128 <= act_min <= act_max <= 127:
        raise ValueError("要 -128 ≤ act_min ≤ act_max ≤ 127")


def _windows(x, fh, fw, sh, sw, padding):
    """回傳 (值, 遮罩)，形狀 [N, OH, OW, FH×FW, C]。遮罩為假的是 padding 的位置。"""
    if fh < 1 or fw < 1 or sh < 1 or sw < 1:
        raise ValueError("濾波器與 stride 都要 ≥ 1")
    n, h, w, c = x.shape
    oh, ow = conv.output_size(h, fh, sh, padding), conv.output_size(w, fw, sw, padding)
    if oh < 1 or ow < 1:
        raise ValueError("輸出是空的（VALID 時濾波器比輸入大）")
    top, left = conv.padding_before(h, fh, sh, padding), conv.padding_before(w, fw, sw, padding)
    bottom = max((oh - 1) * sh + fh - h - top, 0)
    right = max((ow - 1) * sw + fw - w - left, 0)
    pad = ((0, 0), (top, bottom), (left, right), (0, 0))
    xp = np.pad(x, pad)
    mp = np.pad(np.ones_like(x, dtype=bool), pad, constant_values=False)
    vals = np.empty((n, oh, ow, fh * fw, c), dtype=np.int64)
    mask = np.empty((n, oh, ow, fh * fw, c), dtype=bool)
    for oy in range(oh):
        for ox in range(ow):
            ys, xs = slice(oy * sh, oy * sh + fh), slice(ox * sw, ox * sw + fw)
            vals[:, oy, ox] = xp[:, ys, xs, :].reshape(n, fh * fw, c)
            mask[:, oy, ox] = mp[:, ys, xs, :].reshape(n, fh * fw, c)
    return vals, mask


def max_pool(x, fh, fw, sh, sw, padding, act_min=-128, act_max=127):
    _check_act(act_min, act_max)
    vals, mask = _windows(np.asarray(x, dtype=np.int64), fh, fw, sh, sw, padding)
    out = np.where(mask, vals, np.iinfo(np.int64).min).max(axis=3)  # padding 的位置不會被選到
    return np.clip(out, act_min, act_max)


def avg_pool(x, fh, fw, sh, sw, padding, act_min=-128, act_max=127):
    _check_act(act_min, act_max)
    vals, mask = _windows(np.asarray(x, dtype=np.int64), fh, fw, sh, sw, padding)
    total = np.where(mask, vals, 0).sum(axis=3)
    count = mask.sum(axis=3)
    # 規格 8.1：.5 遠離 0。先在絕對值上做「加一半再向下取整」，再把符號放回去（等於 C 的截斷除法）。
    avg = np.sign(total) * ((np.abs(total) + count // 2) // count)
    return np.clip(avg, act_min, act_max)


def relu(x, zp):
    if not -128 <= zp <= 127:
        raise ValueError("zero point 要在 int8 的範圍")
    return np.maximum(np.asarray(x, dtype=np.int64), zp)


def fully_connected(x, w, bias, in_zp, out_zp, m, s, act_min=-128, act_max=127):
    """x：[N, H, W, C]（每筆照 NHWC 攤平）；w：[C_out, K]。回傳 ([N, 1, 1, C_out] 的輸出, 累加器)。"""
    x, w = np.asarray(x, dtype=np.int64), np.asarray(w, dtype=np.int64)
    n = x.shape[0]
    flat = x.reshape(n, -1)
    if w.ndim != 2 or w.shape[1] != flat.shape[1]:
        raise ValueError("權重要是 [C_out, K]，K = H × W × C")
    if (w == -128).any():
        raise ValueError("權重是對稱的 int8，不能有 -128")
    _check_act(act_min, act_max)
    acc = (flat - in_zp) @ w.T  # [N, C_out]
    if bias is not None:
        acc = acc + np.asarray(bias, dtype=np.int64)
    if acc.min() < -(2**31) or acc.max() > 2**31 - 1:
        raise OverflowError("累加器超出 int32")
    out = quant.requantize(acc, np.asarray(m, dtype=np.int64), np.asarray(s, dtype=np.int64), out_zp,
                           act_min, act_max)
    return out.reshape(n, 1, 1, -1), acc.reshape(n, 1, 1, -1)
