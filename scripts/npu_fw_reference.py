#!/usr/bin/env python3
"""scripts/npu_fw_reference.py — 韌體 npu_demo 的標準答案（Step 18）。

用功能模型（`bitexact npu-run --dump`）跑同樣的影像，照韌體同樣的格式印出結果，給 tests/test_npu_fw.sh 逐行比對：

    layer <i> <H>x<W>x<C> crc 0x<8 位十六進位>   第 i 層的輸出，每張接著算的 CRC-32（zlib.crc32 的接續算法）
    pred <每張的預測，一個數字一張>                 最後一層輸出最大的通道（同分取小的）
    correct <答對>/<張數>

用法：scripts/npu_fw_reference.py --bitexact <路徑> [--model 檔] [--images 檔] [--count N]
結束碼：0 = 印完；2 = 無法產生（工具不在、檔案讀不了、格式不對）。
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def die(msg):
    print(f"npu_fw_reference：{msg}", file=sys.stderr)
    sys.exit(2)


def read_dump(path):
    """docs/model-format.md 的逐層傾印：回傳 [張][層] = (形狀 (h, w, c), 輸出位元組)。"""
    with open(path, "rb") as f:
        b = f.read()
    if b[:4] != b"BXDP":
        die(f"{path} 不是逐層傾印檔")
    _, n, layers = struct.unpack_from("<III", b, 4)
    pos = 16
    out = []
    for _ in range(n):
        row = []
        for _ in range(layers):
            nn, h, w, c = struct.unpack_from("<iiii", b, pos)
            has_acc = b[pos + 16]
            pos += 17
            count = nn * h * w * c
            row.append(((h, w, c), b[pos:pos + count]))
            pos += count + (4 * count if has_acc else 0)
        out.append(row)
    if pos != len(b):
        die(f"{path} 的長度不對")
    return out


def labels(path, n):
    with open(path, "rb") as f:
        b = f.read()
    _, _, total, h, w, c = struct.unpack_from("<4sIIiii", b, 0)
    size = h * w * c
    return [b[24 + k * (1 + size)] for k in range(min(n, total))]


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--bitexact", required=True)
    ap.add_argument("--model", default=os.path.join(ROOT, "models", "tiny_cnn.bin"))
    ap.add_argument("--images", default=os.path.join(ROOT, "models", "test_inputs.bin"))
    ap.add_argument("--count", type=int, default=100)
    a = ap.parse_args()
    if a.count < 1:
        die("--count 要是正整數")
    with tempfile.TemporaryDirectory() as tmp:
        dump = os.path.join(tmp, "dump.bin")
        r = subprocess.run([a.bitexact, "npu-run", a.model, a.images, "--count", str(a.count), "--dump", dump],
                           capture_output=True, text=True)
        if r.returncode != 0:
            die(f"npu-run 失敗：{r.stderr.strip()}")
        images = read_dump(dump)
    truth = labels(a.images, a.count)
    for k in range(len(images[0])):
        crc = 0
        for row in images:
            crc = zlib.crc32(row[k][1], crc)
        h, w, c = images[0][k][0]
        print(f"layer {k} {h}x{w}x{c} crc 0x{crc:08x}")
    if len(images[0][-1][1]) > 10:
        die("最後一層超過 10 類：預測一張印一個數字，和韌體的格式對不上")
    preds = []
    for row in images:
        last = [x - 256 if x > 127 else x for x in row[-1][1]]
        preds.append(last.index(max(last)))  # index() 找第一個：同分取小的
    print("pred " + "".join(str(p) for p in preds))
    print(f"correct {sum(p == t for p, t in zip(preds, truth))}/{len(preds)}")


if __name__ == "__main__":
    main()
