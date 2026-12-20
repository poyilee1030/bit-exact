"""scripts/golden/conv.py — 卷積與 depthwise 卷積的 NumPy 參考實作（Step 12）。

照 docs/quant-spec.md 第 7 節寫，不參考 src/npu/conv.cpp。刻意用和 C++ 不同的做法：
C++ 照 TFLite 跳過圖外的點；這裡先用 np.pad 把輸入的四周**填上輸入的 zero point**，再對每個輸出位置
取一整塊窗口相乘加總。兩種做法在規格上等價（zero point 減掉 zero point 是 0），結果相同才算數。
張量都是 NHWC 的 int64 陣列；回傳 (輸出 int8 值, 累加器 int32 值)，都是 int64 陣列。
"""
import numpy as np

import quant

INT32_MIN = -(2**31)
INT32_MAX = 2**31 - 1


def output_size(n, f, stride, padding):
    """規格 7.2。"""
    if padding == "same":
        return (n + stride - 1) // stride
    return (n + stride - f) // stride  # valid


def padding_before(n, f, stride, padding):
    """規格 7.2：前面的 padding；多的一格在後面。"""
    if padding != "same":
        return 0
    total = max((output_size(n, f, stride, padding) - 1) * stride + f - n, 0)
    return total // 2


def _check(w, stride_h, stride_w, in_zp, out_zp):
    """和 C++ 一樣檢查參數（用 ValueError，不用 assert：python -O 會拿掉 assert）。"""
    if stride_h < 1 or stride_w < 1:
        raise ValueError("stride 要 ≥ 1")
    if not (-128 <= in_zp <= 127 and -128 <= out_zp <= 127):
        raise ValueError("zero point 要在 int8 的範圍")
    if (w == -128).any():
        raise ValueError("權重是對稱的 int8，不能有 -128（規格 7.1）")


def _pad(x, fh, fw, stride_h, stride_w, padding, in_zp):
    """把輸入四周填上 zero point，回傳 (填好的陣列, 輸出高, 輸出寬)。"""
    _, h, w, _ = x.shape
    oh, ow = output_size(h, fh, stride_h, padding), output_size(w, fw, stride_w, padding)
    if oh < 1 or ow < 1:
        raise ValueError("輸出是空的（VALID 時濾波器比輸入大）")
    top, left = padding_before(h, fh, stride_h, padding), padding_before(w, fw, stride_w, padding)
    bottom = max((oh - 1) * stride_h + fh - h - top, 0)
    right = max((ow - 1) * stride_w + fw - w - left, 0)
    xp = np.pad(x, ((0, 0), (top, bottom), (left, right), (0, 0)), constant_values=in_zp)
    return xp, oh, ow


def _finish(acc, bias, out_zp, m, s, act_min, act_max):
    if bias is not None:
        acc = acc + np.asarray(bias, dtype=np.int64)  # 最後一維（通道）對齊
    if acc.min() < INT32_MIN or acc.max() > INT32_MAX:
        raise OverflowError("累加器超出 int32（規格 7.4）")
    out = quant.requantize(acc, np.asarray(m, dtype=np.int64), np.asarray(s, dtype=np.int64), out_zp,
                           act_min, act_max)
    return out, acc


def conv2d(x, w, bias, stride_h, stride_w, padding, in_zp, out_zp, m, s, act_min=-128, act_max=127):
    """x：[N, H, W, Cin]；w：[Cout, FH, FW, Cin]；m、s：每個輸出通道一個。"""
    x, w = np.asarray(x, dtype=np.int64), np.asarray(w, dtype=np.int64)
    cout, fh, fw, cin = w.shape
    if x.shape[3] != cin:
        raise ValueError("濾波器的輸入通道數和輸入不同")
    _check(w, stride_h, stride_w, in_zp, out_zp)
    xp, oh, ow = _pad(x, fh, fw, stride_h, stride_w, padding, in_zp)
    xc = xp - in_zp  # 填的 zero point 在這裡變成 0
    acc = np.zeros((x.shape[0], oh, ow, cout), dtype=np.int64)
    for oy in range(oh):
        for ox in range(ow):
            win = xc[:, oy * stride_h:oy * stride_h + fh, ox * stride_w:ox * stride_w + fw, :]  # [N, FH, FW, Cin]
            acc[:, oy, ox, :] = np.einsum("nhwc,ohwc->no", win, w)
    return _finish(acc, bias, out_zp, m, s, act_min, act_max)


def depthwise_conv2d(x, w, bias, stride_h, stride_w, padding, depth_multiplier, in_zp, out_zp, m, s,
                     act_min=-128, act_max=127):
    """x：[N, H, W, Cin]；w：[1, FH, FW, Cin × M]；輸出通道 oc = ic × M + j。"""
    x, w = np.asarray(x, dtype=np.int64), np.asarray(w, dtype=np.int64)
    _, fh, fw, cout = w.shape
    cin = x.shape[3]
    if depth_multiplier < 1 or w.shape[0] != 1 or cout != cin * depth_multiplier:
        raise ValueError("depthwise 的濾波器要是 [1, FH, FW, C_in × M]")
    _check(w, stride_h, stride_w, in_zp, out_zp)
    xp, oh, ow = _pad(x, fh, fw, stride_h, stride_w, padding, in_zp)
    # 每個輸入通道複製 M 份，排成 ic × M + j 的順序，之後就和濾波器的通道一一對應
    xc = np.repeat(xp - in_zp, depth_multiplier, axis=3)
    acc = np.zeros((x.shape[0], oh, ow, cout), dtype=np.int64)
    for oy in range(oh):
        for ox in range(ow):
            win = xc[:, oy * stride_h:oy * stride_h + fh, ox * stride_w:ox * stride_w + fw, :]
            acc[:, oy, ox, :] = (win * w).sum(axis=(1, 2))
    return _finish(acc, bias, out_zp, m, s, act_min, act_max)
