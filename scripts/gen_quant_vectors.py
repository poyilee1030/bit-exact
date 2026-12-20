#!/usr/bin/env python3
"""scripts/gen_quant_vectors.py — 用 NumPy 參考實作產生再量化的測試向量（Step 11）。

用法：scripts/gen_quant_vectors.py <輸出目錄>            寫出 requant.bin 與 qmult.bin
      scripts/gen_quant_vectors.py --check <目錄>        重新產生，和目錄裡的兩個檔案逐位元組比較

亂數用自己寫的 splitmix64（不用 NumPy 的亂數）：NumPy 不保證不同版本產生同樣的數列，
回歸要重新產生一次、和入庫的檔案逐位元組比較，所以數列必須在任何版本、任何機器上都一樣。

檔案格式（小端序）：
  標頭 16 位元組：魔術字（4 個 ASCII）、版本 u32 = 1、筆數 u32、每筆的位元組數 u32
  requant.bin（魔術字 BXRQ，每筆 15 位元組）：
      acc i32、multiplier i32、shift i8、output_zero_point i8、MBQM 的結果 i32、requantize 的結果 i8
  qmult.bin（魔術字 BXQM，每筆 16 位元組）：
      real f64、multiplier i32、shift i32
結束碼：0 = 寫好了（或 --check 相同）、1 = --check 不同、2 = 用法錯誤。
"""
import math
import struct
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent / "golden"))
import quant  # noqa: E402

N_REQUANT = 100_000
N_QMULT = 10_000
MASK64 = (1 << 64) - 1


class SplitMix64:
    def __init__(self, seed):
        self.state = seed & MASK64

    def next(self):
        self.state = (self.state + 0x9E3779B97F4A7C15) & MASK64
        z = self.state
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK64
        return z ^ (z >> 31)

    def range(self, lo, hi):
        """[lo, hi] 裡的整數（有一點點偏差無所謂：這裡要的是覆蓋，不是統計性質）。"""
        return lo + self.next() % (hi - lo + 1)

    def unit(self):
        """[0, 1) 的 double，53 位元。"""
        return (self.next() >> 11) / float(1 << 53)


I32_MIN, I32_MAX = -(2**31), 2**31 - 1
EDGES = [I32_MIN, I32_MIN + 1, -(2**30), -2, -1, 0, 1, 2, 2**30, I32_MAX - 1, I32_MAX]


def requant_inputs(rng):
    """每一類各佔一定比例；回傳 (acc, m, s, zp) 的清單。"""
    rows = []
    for i in range(N_REQUANT):
        kind = i % 20
        zp = rng.range(-128, 127)
        if kind < 12:  # 60 %：一般情形。正規化的乘數 [2^30, 2^31)；右移量選成結果大約落在 int8 附近，
            # 才不會大部分都飽和（飽和會蓋掉捨入的錯）。一半是任意大小的累加器，一半是卷積常見的大小。
            acc = rng.range(I32_MIN, I32_MAX) if kind < 6 else rng.range(-(2**20), 2**20)
            target = rng.range(0, 8)  # 結果大約是 2^target
            shift = max(-31, min(0, target - abs(acc).bit_length()))
            rows.append((acc, rng.range(2**30, I32_MAX), shift, zp))
        elif kind < 15:  # 15 %：捨入的邊界。m = 2^30（×0.5），讓 SRDHM 與 RDBPOT 都碰到 .5 附近
            e = rng.range(1, 15)
            q = rng.range(-(2**12), 2**12)
            d = rng.range(-1, 1)
            b = rng.range(0, 1)
            acc = 2 * (q * (1 << e) + (1 << (e - 1)) + d) + b
            rows.append((acc, 2**30, -e, zp))
        elif kind < 17:  # 10 %：極端值的組合，含左移
            rows.append((EDGES[rng.range(0, len(EDGES) - 1)], EDGES[rng.range(0, len(EDGES) - 1)],
                         rng.range(-31, 30), zp))
        else:  # 15 %：任何 int32 的乘數（含負的）、任何位移
            rows.append((rng.range(I32_MIN, I32_MAX), rng.range(I32_MIN, I32_MAX), rng.range(-31, 30), zp))
    return rows


def qmult_inputs(rng):
    reals = []
    for i in range(N_QMULT):
        kind = i % 10
        if kind < 5:  # 一般的比例：[0.5, 1) × 2^[-35, 4]
            reals.append(math.ldexp(0.5 + 0.5 * rng.unit(), rng.range(-35, 4)))
        elif kind < 7:  # q × 2^31 剛好是 .5：q = (2k + 1) / 2^32
            k = rng.range(2**30, 2**31 - 1)
            reals.append(math.ldexp((2 * k + 1) / 2.0**32, rng.range(-33, 3)))
        elif kind < 8:  # 會進位到 2^31 的 q
            reals.append(math.ldexp(1.0 - math.ldexp(rng.unit(), -33), rng.range(-30, 3)))
        else:  # 很小、很大的（含位移超過 30、要夾住的）
            reals.append(math.ldexp(0.5 + 0.5 * rng.unit(), rng.range(-45, 40)))
    return reals


def build(magic, record_size, payload, count):
    return magic + struct.pack("<III", 1, count, record_size) + payload


def generate():
    """回傳 {檔名: 內容}。"""
    rng = SplitMix64(20261220)
    rows = requant_inputs(rng)
    acc, m, s, zp = (np.array(col, dtype=np.int64) for col in zip(*rows))
    mb = quant.mbqm(acc, m, s)
    res = quant.requantize(acc, m, s, zp)
    payload = b"".join(struct.pack("<iibbib", *map(int, r)) for r in zip(acc, m, s, zp, mb, res))
    files = {"requant.bin": build(b"BXRQ", 15, payload, len(rows))}
    reals = qmult_inputs(rng)
    payload = b"".join(struct.pack("<dii", r, *quant.quantize_multiplier(r)) for r in reals)
    files["qmult.bin"] = build(b"BXQM", 16, payload, len(reals))
    return files


def check(directory, files):
    """和目錄裡的檔案比；不同時說出第一個不同的是第幾筆。"""
    ok = True
    for name, want in files.items():
        p = directory / name
        got = p.read_bytes() if p.exists() else b""
        if got == want:
            print(f"SAME  {name}：{len(want)} 位元組相同")
            continue
        ok = False
        if len(got) != len(want):
            print(f"DIFF  {name}：大小不同（檔案 {len(got)}、重新產生 {len(want)} 位元組）")
            continue
        first = next(i for i in range(len(want)) if got[i] != want[i])
        size = struct.unpack_from("<I", want, 12)[0]
        where = "標頭" if first < 16 else f"第 {(first - 16) // size} 筆"
        print(f"DIFF  {name}：第 {first} 個位元組起不同（{where}）")
    return ok


def main(argv):
    args = argv[1:]
    checking = bool(args) and args[0] == "--check"
    if checking:
        args = args[1:]
    if len(args) != 1:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    out = Path(args[0])
    files = generate()
    if checking:
        return 0 if check(out, files) else 1
    out.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        (out / name).write_bytes(data)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
