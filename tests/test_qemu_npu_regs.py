#!/usr/bin/env python3
"""tests/test_qemu_npu_regs.py — Step 45：NPU 在 QEMU 裡的暫存器、重設與中斷線，和 C 介面逐次相同。
兩塊板子都測（Step 48）：自己的 -M bitexact，和給 Linux 用的 -M virt。

同一串隨機的讀寫做兩遍：一遍經 qtest 送進 QEMU，一遍用 ctypes 直接叫同一個 libbitexact_npu.so。
C 介面本身對不對，由 test/test_npu_c_api.cpp 和 NpuDevice 比過。
用法：tests/test_qemu_npu_regs.py --lib libbitexact_npu.so [--qemu PREFIX]
結束碼：0 = 全過、1 = 有測試沒過、2 = 找不到 QEMU 或函式庫。
"""
import argparse
import ctypes as C
import random
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from qemu_qtest import DEFAULT_PREFIX, Qtest, escaped  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
PREFIX = DEFAULT_PREFIX
LIB = None
RAM, RAM_SIZE = 0x80000000, 16 << 20
NPU = 0x10010000

# 暫存器的名字、位移、重置值：從產生的標頭讀，和 C 用的是同一張表。
REGS = {int(off, 16): (name, int(reset, 16)) for name, off, reset in re.findall(
    r"^\s*X\((\w+), (0x[0-9a-fA-F]+)u?, (0x[0-9a-fA-F]+)u?,", (ROOT / "include/bitexact/npu/regs.h").read_text(encoding="utf-8"), re.M)}
CTRL, STATUS = 0x010, 0x014
START, IRQ_EN, SOFT_RESET = 1, 2, 1 << 31

DMA = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint32, C.c_void_p, C.c_uint32, C.c_int)


class Api(C.Structure):  # include/bitexact/npu/c_api.h 的 bx_npu_api
    _fields_ = [("version", C.c_uint32),
                ("create", C.CFUNCTYPE(C.c_void_p, C.c_uint32, C.c_uint32, DMA, C.c_void_p)),
                ("destroy", C.CFUNCTYPE(None, C.c_void_p)),
                ("read", C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint32, C.c_uint, C.POINTER(C.c_uint32))),
                ("write", C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint32, C.c_uint, C.c_uint32)),
                ("irq", C.CFUNCTYPE(C.c_int, C.c_void_p)),
                ("cycles_to_event", C.CFUNCTYPE(C.c_uint64, C.c_void_p)),
                ("run_to_event", C.CFUNCTYPE(C.c_int, C.c_void_p)),
                ("reset", C.CFUNCTYPE(C.c_int, C.c_void_p)),
                ("error", C.CFUNCTYPE(C.c_char_p, C.c_void_p))]


class Model:
    """直接用函式庫的那一份，當標準答案。dma(位址, 資料指標, 位元組數, 是不是寫) → 0 或 1。"""

    def __init__(self, dma):
        lib = C.CDLL(str(LIB))
        lib.bx_npu_get_api.restype = C.POINTER(Api)
        self.api = lib.bx_npu_get_api().contents
        self.dma = DMA(lambda _, addr, data, size, w: dma(addr, data, size, w))  # 要留著，不然會被回收
        self.npu = self.api.create(RAM, RAM_SIZE, self.dma, None)

    def read(self, off):
        v = C.c_uint32()
        assert self.api.read(self.npu, off, 4, C.byref(v)) == 0
        return v.value

    def write(self, off, value):
        assert self.api.write(self.npu, off, 4, value) == 0

    def irq(self):
        return self.api.irq(self.npu)

    def reset(self):
        assert self.api.reset(self.npu) == 0

    def cycles(self):
        return self.api.cycles_to_event(self.npu)

    def finish(self):
        assert self.api.run_to_event(self.npu) == 0


def machine(*args):
    return Qtest("-M", f"bitexact,tohost={RAM + 0x1000:#x},npu-lib={escaped(LIB)}", *args, prefix=PREFIX)


def virt(*args, npu=True):
    """QEMU 內建的 virt 板子（64 位元），多接一個 NPU（qemu/patches/0002）。"""
    return Qtest("-M", "virt" + (f",npu-lib={escaped(LIB)}" if npu else ""), "-bios", "none", *args, prefix=PREFIX, target="riscv64")


class NpuRegisters(unittest.TestCase):
    def test_reset_values(self):
        self.assertGreater(len(REGS), 15)
        with machine() as q:
            q.write(NPU + 0x024, 0x12345678)
            q.write(NPU + CTRL, IRQ_EN)
            q.reset()
            for off, (name, reset) in REGS.items():
                self.assertEqual(q.read(NPU + off), reset, name)

    def test_random_traffic_matches_the_model(self):
        for name, board in (("bitexact", machine), ("virt", virt)):
            with self.subTest(board=name):
                self.random_traffic(board("-m", "16M"))

    def random_traffic(self, qemu):
        """2 萬次讀寫、重設、撥時鐘。RAM 裡都是 0（不是合法的層），所以每次啟動都會在 C_START 個週期之後出錯。
        真的算完一層的，在 tests/test_qemu_npu_random.py。"""
        rng = random.Random(45)

        def empty_ram(addr, data, size, is_write):  # RAM 以外的，模型自己會先擋下
            C.memset(data, 0, size)
            return 0
        model = Model(empty_ram)
        now, finish = 0, None  # 奈秒；finish 是模型這一層做完的時刻
        raised = 0
        with qemu as q:
            q.watch_irq("/machine/npu", "sysbus-irq")
            for step in range(20000):
                off = rng.choice(list(REGS)) if rng.random() < 0.95 else rng.randrange(0x400) * 4
                name = REGS.get(off, (f"0x{off:03x}", 0))[0]
                if off in (0x020, 0x024, 0x028) and rng.random() < 0.5:  # 三個位址暫存器：一半落在 RAM 裡
                    value = RAM + rng.randrange(RAM_SIZE // 4) * 4
                    q.write(NPU + off, value)
                    model.write(off, value)
                elif rng.random() < 0.1:
                    ns = rng.choice((1, 9, 10, 40, 1000))
                    q.command(f"clock_step {ns}")
                    now += ns
                    if finish is not None and now >= finish:
                        model.finish()
                elif rng.random() < 0.002:
                    q.reset()
                    model.reset()
                elif rng.random() < 0.5:
                    value = rng.getrandbits(32)
                    if off in (0x050, 0x054) and rng.random() < 0.9:  # DMA 視窗大多打開，不然每一層都被它擋下來
                        value = 0 if off == 0x050 else 0xFFFFFFFF
                    if off == CTRL:  # 全部都是隨機的話，一半的寫入是重設，走不到後面的狀態
                        value = rng.choice((START, IRQ_EN, START | IRQ_EN, 0, IRQ_EN, SOFT_RESET | START))
                    q.write(NPU + off, value)
                    model.write(off, value)
                    what = f"寫 {name} = {value:#x}"
                else:
                    self.assertEqual(q.read(NPU + off), model.read(off), f"第 {step} 次，讀 {name}")
                    continue
                left = model.cycles()
                finish = None if left == 0 else now + 10 * left if finish is None else finish
                self.assertEqual(q.irq.get(0, 0), model.irq(), f"第 {step} 次之後的中斷線")
                raised += model.irq()
        self.assertGreater(raised, 500, "中斷線幾乎沒有拉起來過，這個測試沒有測到它")

    def test_snapshot_is_refused(self):
        """模型的狀態存不下來：存檔要被拒絕，不能存出一份少了 NPU 的。"""
        with machine() as q:
            reply = q.qmp("migrate", uri=f"file:{q.tmp.name}/snapshot")
            self.assertIn("bitexact-npu", reply.get("error", {}).get("desc", f"沒有拒絕：{reply}"))

    def test_virt_without_an_npu(self):
        """沒給 npu-lib 的 virt 和原本的一樣：那個位址沒有東西，讀到 0（qtest 不會有 access fault）。"""
        with virt(npu=False) as q:
            self.assertEqual(q.read(NPU), 0)
            self.assertIn("error", q.qmp("qom-list", path="/machine/npu"))

    def test_virt_npu_reaches_only_4_gib(self):
        """RAM 從 2 GiB 開始；NPU 的位址是 32 位元，再大的 RAM 也只看得到前 2 GiB。"""
        for ram, seen in (("128M", 128 << 20), ("2G", 2 << 30), ("4G", 2 << 30)):
            with virt("-m", ram) as q:
                self.assertEqual(q.qmp("qom-get", path="/machine/npu", property="ram-size"), {"return": seen}, ram)

    def test_id_can_be_faked(self):
        """只給測試驅動用的參數：ID 換成別的值，其他暫存器不變。"""
        with virt("-global", "bitexact-npu.x-test-id=0x12345678") as q:
            self.assertEqual(q.read(NPU), 0x12345678)
            self.assertEqual(q.read(NPU + 4), REGS[4][1])

    def boot_fails(self, lib, why):
        p = subprocess.run([str(PREFIX / "bin/qemu-system-riscv32"), "-M", f"bitexact,tohost={RAM + 0x1000:#x},npu-lib={escaped(lib)}",
                            "-nodefaults", "-display", "none", "-accel", "qtest"], capture_output=True, text=True, timeout=10)
        self.assertEqual(p.returncode, 2, "載不進來是 2，和韌體沒過的 1 分開")
        self.assertIn(why, p.stderr)

    def test_wrong_library_is_refused(self):
        self.boot_fails("/nonexistent.so", "cannot open shared object")
        with tempfile.TemporaryDirectory() as d:
            def so(name, code):
                subprocess.run(["cc", "-shared", "-fPIC", "-x", "c", "-", "-o", f"{d}/{name}"], input=code, text=True, check=True)
                return f"{d}/{name}"
            self.boot_fails(so("empty.so", "int x;"), "not an NPU model")
            # 只有第一個欄位：外殼看到版本不同就要停，不能碰後面的
            self.boot_fails(so("old.so", "static const unsigned v = 999; const void *bx_npu_get_api(void) { return &v; }"),
                            "speaks API version 999, this QEMU speaks 1")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--qemu", type=Path, default=DEFAULT_PREFIX)
    ap.add_argument("--lib", type=Path, required=True)
    a, rest = ap.parse_known_args()
    PREFIX, LIB = a.qemu, a.lib.resolve()
    for need in (PREFIX / "bin/qemu-system-riscv32", LIB):
        if not need.exists():
            print(f"無法量測：找不到 {need}；先跑 scripts/regress.sh --group qemu", file=sys.stderr)
            sys.exit(2)
    unittest.main(argv=[sys.argv[0], *rest])
