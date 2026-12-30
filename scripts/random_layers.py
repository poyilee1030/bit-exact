#!/usr/bin/env python3
"""scripts/random_layers.py — 隨機層的題目檔（BXRL，Step 46）：讀進來，用 NumPy 算出答案附在後面。

題目由 test/tools/dump_random_layers.cpp 產生（格式寫在那裡的開頭）。答案來自 scripts/golden/：
和 C++ 的模型各自照規格寫，沒有共用程式，所以模型算錯時看得出來。

用法：scripts/random_layers.py <題目檔> <題目加答案的檔>
結束碼：0 = 寫好；1 = 溢不溢位、輸出形狀和 C++ 說的不同；2 = 檔案讀不了。
"""
from __future__ import annotations

import struct
import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent / "golden"))
import model  # noqa: E402

FIELDS = ("seed", "in_h", "in_w", "in_c", "in_zp", "out_h", "out_w", "out_c", "cycles", "overflow")


@dataclass
class Layer:
    seed: int
    in_h: int
    in_w: int
    in_c: int
    in_zp: int
    out_h: int
    out_w: int
    out_c: int
    cycles: int      # 架構模型算的總週期
    overflow: int    # 1：累加器超出 int32，沒有答案可比
    record: bytes    # 規格 7.1 的層紀錄
    input: bytes
    output: bytes | None = None  # NumPy 的答案；溢位的層是全 0

    @property
    def out_bytes(self) -> int:
        return self.out_h * self.out_w * self.out_c

    def __str__(self) -> str:
        kind = model.TYPES[struct.unpack_from("<I", self.record)[0]]
        return (f"種子 {self.seed}（{kind}，{self.in_h}×{self.in_w}×{self.in_c} → "
                f"{self.out_h}×{self.out_w}×{self.out_c}，{self.cycles} 週期）")

    def solve(self) -> None:
        """NumPy 自己讀層紀錄、自己算。"""
        header = b"BXNN" + struct.pack("<IIiiifi", 1, 1, self.in_h, self.in_w, self.in_c, 1.0, self.in_zp)
        m = model.parse_model(header + self.record)
        x = np.frombuffer(self.input, dtype=np.int8).reshape(1, self.in_h, self.in_w, self.in_c)
        try:
            out = model.run_model(m, x)[0][0]
        except OverflowError:
            if not self.overflow:
                raise ValueError(f"{self}：NumPy 溢位，C++ 沒有") from None
            self.output = bytes(self.out_bytes)
            return
        if self.overflow:
            raise ValueError(f"{self}：C++ 溢位，NumPy 沒有")
        if out.reshape(-1).size != self.out_bytes or (out.ndim == 4 and out.shape[1:] != (self.out_h, self.out_w, self.out_c)):
            raise ValueError(f"{self}：NumPy 的輸出形狀是 {out.shape[1:]}")
        self.output = out.astype(np.int8).tobytes()


def load(path) -> list[Layer]:
    b = Path(path).read_bytes()
    magic, version, count, solved = struct.unpack_from("<4sIII", b)
    if magic != b"BXRL" or version != 1:
        raise ValueError(f"{path} 不是版本 1 的 BXRL")
    pos, out = 16, []

    def take(n):
        nonlocal pos
        if pos + n > len(b):
            raise ValueError(f"{path} 被截斷")
        pos += n
        return b[pos - n:pos]

    for _ in range(count):
        *head, rec_n, in_n = struct.unpack("<12i", take(48))
        layer = Layer(*head, record=take(rec_n), input=take(in_n))
        if solved:
            layer.output = take(layer.out_bytes)
        out.append(layer)
    if pos != len(b):
        raise ValueError(f"{path} 最後有多餘的位元組")
    return out


def save(path, layers: list[Layer]) -> None:
    parts = [struct.pack("<4sIII", b"BXRL", 1, len(layers), 1)]
    for x in layers:
        parts += [struct.pack("<12i", *(getattr(x, f) for f in FIELDS), len(x.record), len(x.input)), x.record, x.input, x.output]
    Path(path).write_bytes(b"".join(parts))


def main() -> int:
    if len(sys.argv) != 3:
        print("用法：scripts/random_layers.py <題目檔> <題目加答案的檔>", file=sys.stderr)
        return 2
    try:
        layers = load(sys.argv[1])
    except (OSError, ValueError, struct.error) as e:
        print(f"random_layers：{e}", file=sys.stderr)
        return 2
    try:
        for x in layers:
            x.solve()
    except ValueError as e:
        print(f"random_layers：{e}", file=sys.stderr)
        return 1
    save(sys.argv[2], layers)
    kinds = {}
    for x in layers:
        k = model.TYPES[struct.unpack_from("<I", x.record)[0]]
        kinds[k] = kinds.get(k, 0) + 1
    print(f"{len(layers)} 層：" + "、".join(f"{k} {n}" for k, n in sorted(kinds.items())) + f"；溢位 {sum(x.overflow for x in layers)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
