#!/usr/bin/env python3
"""scripts/gen_conv_vectors.py — 用 NumPy 參考實作產生卷積的測試向量（Step 12）。

用法：scripts/gen_conv_vectors.py <輸出目錄>            寫出 conv.bin 與 dwconv.bin（各 1000 組）
      scripts/gen_conv_vectors.py --check <目錄>        重新產生，和目錄裡的兩個檔案逐位元組比較

亂數用 scripts/golden/rng.py 的 splitmix64（理由見那裡）。

檔案格式（小端序）：
  標頭 12 位元組：魔術字 BXCV（卷積）或 BXDW（depthwise）、版本 u32 = 1、組數 u32
  每一組：
    15 個 i32：N H W Cin  FH FW Cout  stride_h stride_w  padding（0 = VALID、1 = SAME）  depth_multiplier
               input_zero_point output_zero_point act_min act_max
    Cout 組 (m i32, s i32, bias i32)
    輸入 int8 × N·H·W·Cin（NHWC）
    濾波器 int8：卷積 Cout·FH·FW·Cin（OHWI）；depthwise FH·FW·Cout（[1, FH, FW, Cout]）
    累加器 i32 × N·OH·OW·Cout、輸出 int8 × N·OH·OW·Cout（NHWC，NumPy 算的答案）
結束碼：0 = 寫好了（或 --check 相同）、1 = --check 不同、2 = 用法錯誤。
"""
import math
import struct
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent / "golden"))
import conv  # noqa: E402
import quant  # noqa: E402
from rng import SplitMix64  # noqa: E402

N_CASES = 1000


def random_case(rng, depthwise):
    n = 2 if rng.range(0, 9) == 0 else 1
    h, w = rng.range(1, 9), rng.range(1, 9)
    cin = rng.range(1, 6)
    mult = rng.range(1, 3) if depthwise else 1
    cout = cin * mult if depthwise else rng.range(1, 6)
    padding = rng.range(0, 1)  # 0 = VALID、1 = SAME
    fh, fw = rng.range(1, 4), rng.range(1, 4)
    if padding == 0:  # VALID：濾波器不能比輸入大
        fh, fw = min(fh, h), min(fw, w)
    sh, sw = rng.range(1, 3), rng.range(1, 3)
    in_zp = rng.range(-128, 127)
    out_zp = rng.range(-30, 30)
    act_min, act_max = (out_zp, 127) if rng.range(0, 4) == 0 else (-128, 127)  # 兩成是 ReLU
    x = [rng.range(-128, 127) for _ in range(n * h * w * cin)]
    wshape = (1, fh, fw, cout) if depthwise else (cout, fh, fw, cin)
    wt = [rng.range(-127, 127) for _ in range(math.prod(wshape))]  # 權重對稱：沒有 -128
    k = fh * fw * (1 if depthwise else cin)
    # 比例照累加器的大小選：累加器大約是 √K × 10^4，乘上 M 之後大約落在 ±60，才不會大多飽和。
    ms = []
    for _ in range(cout):
        real = 60.0 / (math.sqrt(k) * 1.1e4) * (0.5 + 1.5 * rng.unit())
        mq, sq = quant.quantize_multiplier(real)
        ms.append((mq, sq, rng.range(-(2**15), 2**15)))
    return dict(n=n, h=h, w=w, cin=cin, fh=fh, fw=fw, cout=cout, sh=sh, sw=sw, padding=padding, mult=mult,
                in_zp=in_zp, out_zp=out_zp, act_min=act_min, act_max=act_max, x=x, wt=wt, wshape=wshape, ms=ms)


def encode(c, depthwise):
    x = np.array(c["x"], dtype=np.int64).reshape(c["n"], c["h"], c["w"], c["cin"])
    wt = np.array(c["wt"], dtype=np.int64).reshape(c["wshape"])
    m = np.array([t[0] for t in c["ms"]], dtype=np.int64)
    s = np.array([t[1] for t in c["ms"]], dtype=np.int64)
    bias = np.array([t[2] for t in c["ms"]], dtype=np.int64)
    pad = "same" if c["padding"] else "valid"
    if depthwise:
        out, acc = conv.depthwise_conv2d(x, wt, bias, c["sh"], c["sw"], pad, c["mult"], c["in_zp"], c["out_zp"],
                                         m, s, c["act_min"], c["act_max"])
    else:
        out, acc = conv.conv2d(x, wt, bias, c["sh"], c["sw"], pad, c["in_zp"], c["out_zp"], m, s,
                               c["act_min"], c["act_max"])
    head = struct.pack("<15i", c["n"], c["h"], c["w"], c["cin"], c["fh"], c["fw"], c["cout"], c["sh"], c["sw"],
                       c["padding"], c["mult"], c["in_zp"], c["out_zp"], c["act_min"], c["act_max"])
    params = b"".join(struct.pack("<3i", *t) for t in c["ms"])
    data = (struct.pack(f"<{len(c['x'])}b", *c["x"]) + struct.pack(f"<{len(c['wt'])}b", *c["wt"]) +
            struct.pack(f"<{acc.size}i", *acc.ravel().tolist()) + struct.pack(f"<{out.size}b", *out.ravel().tolist()))
    return head + params + data, out


def generate():
    files, saturated, total = {}, 0, 0
    for name, magic, depthwise, seed in (("conv.bin", b"BXCV", False, 1212), ("dwconv.bin", b"BXDW", True, 1213)):
        rng = SplitMix64(seed)
        body = []
        for _ in range(N_CASES):
            blob, out = encode(random_case(rng, depthwise), depthwise)
            body.append(blob)
            saturated += int(((out == 127) | (out == -128)).sum())
            total += out.size
        files[name] = magic + struct.pack("<II", 1, N_CASES) + b"".join(body)
    return files, saturated, total


def main(argv):
    args = argv[1:]
    checking = bool(args) and args[0] == "--check"
    if checking:
        args = args[1:]
    if len(args) != 1:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    out = Path(args[0])
    files, saturated, total = generate()
    if checking:
        ok = True
        for name, want in files.items():
            p = out / name
            got = p.read_bytes() if p.exists() else b""
            if got == want:
                print(f"SAME  {name}：{len(want)} 位元組相同")
            else:
                ok = False
                first = next((i for i in range(min(len(got), len(want))) if got[i] != want[i]), min(len(got), len(want)))
                print(f"DIFF  {name}：第 {first} 個位元組起不同（檔案 {len(got)}、重新產生 {len(want)} 位元組）")
        return 0 if ok else 1
    out.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        (out / name).write_bytes(data)
    print(f"寫好了：{', '.join(f'{k} {len(v)} 位元組' for k, v in files.items())}；"
          f"輸出共 {total} 個值，飽和 {saturated} 個（{100 * saturated / total:.1f} %）")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
