"""scripts/golden/quant.py — 再量化的 NumPy 參考實作（Step 11）。

照 docs/quant-spec.md 寫，不參考 src/npu/quant.cpp：兩邊各自從規格長出來，才能互相當裁判。
所有運算都在 int64 陣列上做（int32 的乘積放得下）；需要 C 的語意的地方明寫出來：
  - C 的整數除法向 0 截斷，Python／NumPy 的 // 向下取整：負數時差 1。
  - Python 內建的 round() 是銀行家捨入（.5 往偶數）；規格要的是 .5 遠離 0（C 的 std::round）。
函式都接受純量或同樣長度的陣列，回傳 int64 陣列。
"""
import math

import numpy as np

INT32_MIN = -(2**31)
INT32_MAX = 2**31 - 1


def _i64(v):
    return np.asarray(v, dtype=np.int64)


def _trunc_div(n, d):
    """C 的 n / d（向 0 截斷）。d > 0。"""
    return np.where(n >= 0, n // d, -((-n) // d))


def srdhm(a, b):
    """規格 3.1：a × b ÷ 2^31 四捨五入（.5 往 +∞）；a == b == -2^31 時飽和。"""
    a, b = _i64(a), _i64(b)
    ab = a * b  # |ab| ≤ 2^62，int64 放得下
    nudge = np.where(ab >= 0, 1 << 30, 1 - (1 << 30))
    out = _trunc_div(ab + nudge, 1 << 31)
    return np.where((a == INT32_MIN) & (b == INT32_MIN), INT32_MAX, out)


def rdbpot(x, e):
    """規格 3.2：x ÷ 2^e 四捨五入（.5 遠離 0）。e ∈ [0, 31]，超出丟 ValueError。"""
    x, e = _i64(x), _i64(e)
    if np.any((e < 0) | (e > 31)):
        raise ValueError("RDBPOT：e 要在 [0, 31]")
    mask = (np.int64(1) << e) - 1
    remainder = x & mask  # int64 的二補數，低 e 位和 int32 相同
    threshold = (mask >> 1) + (x < 0)
    return (x >> e) + (remainder > threshold)


def mbqm(x, m, s):
    """規格 3：左移（超出 int32 夾住，3.3）→ SRDHM → RDBPOT。s ∈ [-31, 30]，超出丟 ValueError。"""
    x, m, s = _i64(x), _i64(m), _i64(s)
    if np.any((s < -31) | (s > 30)):
        raise ValueError("MBQM：s 要在 [-31, 30]")
    left = np.maximum(s, 0)
    right = np.maximum(-s, 0)
    shifted = np.clip(x << left, INT32_MIN, INT32_MAX)  # |x| < 2^31、left ≤ 30：< 2^61，不會溢位
    return rdbpot(srdhm(shifted, m), right)


def requantize(acc, m, s, zp, act_min=-128, act_max=127):
    """規格 3.4：MBQM + output_zero_point，夾到 [act_min, act_max]（-128 ≤ act_min ≤ act_max ≤ 127）。"""
    if not -128 <= act_min <= act_max <= 127:
        raise ValueError("requantize：要 -128 ≤ act_min ≤ act_max ≤ 127")
    return np.clip(mbqm(acc, m, s) + _i64(zp), act_min, act_max)


def quantize_multiplier(real):
    """規格 4：浮點比例 → (m, s)。real 要是有限的非負數，否則丟 ValueError。回傳 Python 的 int。"""
    if not math.isfinite(real) or real < 0.0:
        raise ValueError("quantize_multiplier：比例要是有限的非負數")
    if real == 0.0:
        return (0, 0)
    q, s = math.frexp(real)  # real = q × 2^s，q ∈ [0.5, 1)
    scaled = q * 2.0**31  # 只改指數，沒有誤差
    q_fixed = int(math.floor(scaled + 0.5))  # .5 遠離 0（scaled > 0）；不用內建的 round
    assert q_fixed <= 2**31
    if q_fixed == 2**31:
        q_fixed //= 2
        s += 1
    if s < -31:
        return (0, 0)
    if s > 30:  # 太大：夾住，MBQM 的位移才在 [-31, 30]
        return (INT32_MAX, 30)
    return (q_fixed, s)
