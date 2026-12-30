#!/usr/bin/env python3
"""tests/test_qemu_npu_random.py — Step 46：QEMU 裡的 NPU 算 1000 個隨機層，答案和 NumPy 逐位元相同，時間準到 1 奈秒。

經 qtest：不跑 RISC-V 指令，直接把層紀錄與輸入寫進 RAM、寫暫存器、撥時鐘。
題目與答案是 scripts/random_layers.py 產生的檔案。
用法：tests/test_qemu_npu_random.py --layers 題目加答案的檔 --lib libbitexact_npu.so [--qemu PREFIX]
結束碼：0 = 全過、1 = 有測試沒過、2 = 找不到 QEMU、函式庫或題目。
"""
import argparse
import base64
import random
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "tests"), str(ROOT / "scripts")]
import random_layers  # noqa: E402
from qemu_qtest import DEFAULT_PREFIX, Qtest, escaped  # noqa: E402

PREFIX, LIB, LAYERS = DEFAULT_PREFIX, None, []
RAM, RAM_SIZE, NPU, TOHOST = 0x80000000, 16 << 20, 0x10010000, 0x80001000
R = {n: int(v, 16) for n, v in re.findall(r"^#define NPU_(\w+)_OFFSET (0x[0-9a-f]+)u$",
                                          (ROOT / "include/bitexact/npu/regs.h").read_text(encoding="utf-8"), re.M)}
START, IRQ_EN, SOFT_RESET = 1, 2, 1 << 31
BUSY, DONE, ERROR = 1, 2, 4
ERR_ADDR, ERR_OVERFLOW, ERR_BUSY = 5, 6, 1
C_START = 4  # 規格第 2 節
EMPTY = 0xA5  # 輸出區先填滿這個值，看得出有沒有被寫過


class Npu:
    """一台只有 NPU 在動的機器：CPU 停著，時鐘由測試撥。"""

    def __init__(self, *args):
        self.q = Qtest("-M", f"bitexact,tohost={TOHOST:#x},npu-lib={escaped(LIB)}", *args, prefix=PREFIX)
        self.q.watch_irq("/machine/npu", "sysbus-irq")

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.q.__exit__(*exc)

    def __getitem__(self, name):
        return self.q.read(NPU + R[name])

    def __setitem__(self, name, value):
        self.q.write(NPU + R[name], value & 0xFFFFFFFF)

    def poke(self, addr, data):
        self.q.command(f"b64write {addr:#x} {len(data):#x} {base64.b64encode(data).decode()}")

    def peek(self, addr, n):
        return base64.b64decode(self.q.command(f"b64read {addr:#x} {n:#x}")[0])

    def step(self, ns):
        self.q.command(f"clock_step {ns}")

    @property
    def irq(self):
        return self.q.irq.get(0, 0)

    def start(self, x, at=RAM + 0x10000, gap=16):
        """把一層放進 RAM、啟動。回傳輸出區的位址；它前後各有 gap 個位元組也填了 EMPTY。"""
        rec = at
        inp = rec + len(x.record) + gap
        out = inp + len(x.input) + gap
        self.poke(rec, x.record + bytes([EMPTY]) * gap + x.input + bytes([EMPTY]) * (x.out_bytes + 2 * gap))
        for name, value in (("LAYER_ADDR", rec), ("IN_ADDR", inp), ("OUT_ADDR", out), ("IN_H", x.in_h), ("IN_W", x.in_w),
                            ("IN_C", x.in_c), ("IN_ZP", x.in_zp & 0xFF), ("CTRL", START | IRQ_EN)):
            self[name] = value
        return out


def small():
    """一層夠短、不溢位、答案不是全部一樣的卷積，給單獨的情境用。"""
    return next(x for x in LAYERS if not x.overflow and x.record[0] == 1 and len(set(x.output)) > 8 and x.cycles > 100)


class RandomLayers(unittest.TestCase):
    def test_every_layer_matches_numpy_to_the_nanosecond(self):
        rng = random.Random(46)
        with Npu() as npu:
            for x in LAYERS:
                # 位址多半沒有對齊（層紀錄要是 4 的倍數）；輸出區前後各看 16 個位元組，多寫一個都會被發現。
                out = npu.start(x, at=RAM + 0x10000 + 4 * rng.randrange(0x40000), gap=rng.randrange(16, 40))
                empty = bytes([EMPTY]) * (x.out_bytes + 32)
                npu.step(10 * x.cycles - 1)
                self.assertEqual((npu["STATUS"], npu.irq), (BUSY, 0), f"{x}：做完前 1 奈秒的 STATUS 與中斷線")
                self.assertEqual(npu.peek(out - 16, x.out_bytes + 32), empty, f"{x}：做完前 1 奈秒，輸出區已經被動過")
                npu.step(1)
                status = ERROR if x.overflow else DONE
                self.assertEqual((npu["STATUS"], npu.irq, npu["CYCLES"]), (status, 1, x.cycles), f"{x}：STATUS、中斷線、CYCLES")
                self.assertEqual((npu["OUT_H"], npu["OUT_W"], npu["OUT_C"]), (x.out_h, x.out_w, x.out_c), f"{x}：OUT_*")
                got = npu.peek(out - 16, x.out_bytes + 32)
                if x.overflow:  # 輸出區的內容不保證（規格 7.2）
                    self.assertEqual(npu["ERR_CODE"], ERR_OVERFLOW, str(x))
                elif got != empty[:16] + x.output + empty[:16]:
                    i = next(i for i, (a, b) in enumerate(zip(got, empty[:16] + x.output + empty[:16])) if a != b) - 16
                    where = f"第 {i} 個位元組（NumPy {x.output[i]}，QEMU {got[i + 16]}）" if 0 <= i < x.out_bytes else "輸出區外面被寫了"
                    self.fail(f"{x}：輸出不同，{where}")
                npu["STATUS"] = status
                self.assertEqual(npu.irq, 0, f"{x}：清掉 STATUS 之後的中斷線")

    def test_reset_in_the_middle(self):
        """算到一半重設（軟體的與整台機器的）：之後不管過多久，都沒有遲到的中斷或輸出。"""
        x = small()
        for how in ("SOFT_RESET", "system_reset"):
            with self.subTest(how), Npu() as npu:
                out = npu.start(x)
                npu.step(5 * x.cycles)
                if how == "SOFT_RESET":
                    npu["CTRL"] = SOFT_RESET
                else:
                    npu.q.reset()
                npu["CTRL"] = IRQ_EN
                npu.step(100 * x.cycles)
                self.assertEqual((npu["STATUS"], npu["CYCLES"], npu.irq), (0, 0, 0))
                if how == "SOFT_RESET":  # 整台機器重設時 RAM 的內容不保證
                    self.assertEqual(npu.peek(out, x.out_bytes), bytes([EMPTY]) * x.out_bytes)

    def test_reset_then_start_again(self):
        """重設後馬上做同一層：時間從新的 START 算起，不是沿用舊的定時器。"""
        x = small()
        with Npu() as npu:
            npu.start(x)
            npu.step(5 * x.cycles)
            npu["CTRL"] = SOFT_RESET
            out = npu.start(x)
            npu.step(10 * x.cycles - 1)
            self.assertEqual(npu["STATUS"], BUSY)
            npu.step(1)
            self.assertEqual((npu["STATUS"], npu.peek(out, x.out_bytes)), (DONE, x.output))

    def test_second_start_does_not_move_the_finish(self):
        """BUSY 時再寫 START：當下 ERR_BUSY，正在算的那一層照原來的時間做完（規格 7.1）。"""
        x = small()
        with Npu() as npu:
            out = npu.start(x)
            npu.step(5 * x.cycles)
            npu["CTRL"] = START | IRQ_EN
            self.assertEqual((npu["STATUS"], npu["ERR_CODE"], npu.irq), (BUSY | ERROR, ERR_BUSY, 1))
            npu.step(5 * x.cycles - 1)
            self.assertEqual(npu["STATUS"], BUSY | ERROR)
            npu.step(1)
            self.assertEqual((npu["STATUS"], npu.peek(out, x.out_bytes)), (DONE | ERROR, x.output))

    def test_cycle_length_is_a_property(self):
        x = small()
        with Npu("-global", "bitexact-npu.ns-per-cycle=3") as npu:
            npu.start(x)
            npu.step(3 * x.cycles - 1)
            self.assertEqual(npu["STATUS"], BUSY)
            npu.step(1)
            self.assertEqual(npu["STATUS"], DONE)

    def test_addresses_outside_ram(self):
        """第一組是好的，當對照。不在 RAM 裡、超出尾巴、蓋到 tohost 那個裝置（規格第 10 節）：都是 ERR_ADDR，C_START 個週期之後報。"""
        x = small()
        n = len(x.input)
        for reg, addr in (("IN_ADDR", RAM + 0x20000), ("IN_ADDR", 0x10000000), ("IN_ADDR", RAM - 1), ("IN_ADDR", RAM + RAM_SIZE - n + 1), ("IN_ADDR", TOHOST - 1),
                          ("OUT_ADDR", RAM + RAM_SIZE), ("OUT_ADDR", TOHOST + 7), ("LAYER_ADDR", RAM + 2), ("LAYER_ADDR", RAM + RAM_SIZE - 4)):
            with self.subTest(f"{reg}={addr:#x}"), Npu() as npu:
                npu.start(x)
                npu["CTRL"] = SOFT_RESET
                for name, value in (("LAYER_ADDR", RAM + 0x10000), ("IN_ADDR", RAM + 0x20000), ("OUT_ADDR", RAM + 0x30000), ("IN_H", x.in_h),
                                    ("IN_W", x.in_w), ("IN_C", x.in_c), ("IN_ZP", x.in_zp & 0xFF), (reg, addr), ("CTRL", START)):
                    npu[name] = value
                good = addr == RAM + 0x20000
                cycles = x.cycles if good else C_START
                npu.step(10 * cycles - 1)
                self.assertEqual(npu["STATUS"], BUSY)
                npu.step(1)
                self.assertEqual((npu["STATUS"], npu["ERR_CODE"], npu["CYCLES"]), (DONE, 0, cycles) if good else (ERROR, ERR_ADDR, cycles))


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--qemu", type=Path, default=DEFAULT_PREFIX)
    ap.add_argument("--lib", type=Path, required=True)
    ap.add_argument("--layers", type=Path, required=True)
    a, rest = ap.parse_known_args()
    PREFIX, LIB = a.qemu, a.lib.resolve()
    for need in (PREFIX / "bin/qemu-system-riscv32", LIB, a.layers):
        if not need.exists():
            print(f"無法量測：找不到 {need}；先跑 scripts/regress.sh --only qemu-npu-random", file=sys.stderr)
            sys.exit(2)
    LAYERS = random_layers.load(a.layers)
    if len(LAYERS) < 100 or LAYERS[0].output is None:
        print(f"無法量測：{a.layers} 沒有答案，或不到 100 層；用 scripts/random_layers.py 產生", file=sys.stderr)
        sys.exit(2)
    unittest.main(argv=[sys.argv[0], *rest])
