#!/usr/bin/env python3
"""tests/test_qemu_devices.py — 自己寫的 QEMU 裝置（Step 43 起），經 qtest 直接讀寫位址。

預期的行為照 include/bitexact/tohost.h 開頭寫的協定，和模擬器的 ToHost 相同。
用法：tests/test_qemu_devices.py [--qemu PREFIX]（預設 $BITEXACT_QEMU，再來 ~/.local/qemu）
結束碼：0 = 全過、1 = 有測試沒過、2 = 找不到 QEMU。
"""
import argparse
import subprocess
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from qemu_qtest import DEFAULT_PREFIX, QemuGone, Qtest  # noqa: E402

PREFIX = DEFAULT_PREFIX
RAM = 0x80000000
TOHOST = 0x80001000  # 韌體的 link.ld 剛好把它放在這裡


class ToHost(unittest.TestCase):
    def machine(self, *args):
        return Qtest("-M", f"bitexact,tohost={TOHOST:#x}", *args, prefix=PREFIX)

    def ends_with(self, value, code, message):
        with self.machine() as q:
            try:
                q.write(TOHOST, value)
                rc, err = q.wait()
            except QemuGone:
                rc, err = q.wait()
            except subprocess.TimeoutExpired:
                self.fail(f"寫 {value:#x} 到 tohost 之後，QEMU 沒有結束")
            self.assertEqual(rc, code, f"寫 {value:#x} 的結束碼；stderr：{err}")
            self.assertIn(message, err)

    def keeps_running(self, addr, value, size):
        """寫完之後 QEMU 還會回答，才算沒有結束。結束是主迴圈做的，會晚一點，所以多問幾次。"""
        with self.machine() as q:
            try:
                q.write(addr, value, size)
                for _ in range(200):
                    q.read(RAM)
            except QemuGone:
                self.fail(f"用 {size} 個位元組寫 {value:#x} 到 {addr:#x}：不該結束，QEMU 卻結束了")

    def test_one_is_pass(self):
        self.ends_with(1, 0, "")

    def test_odd_is_the_failed_test_number(self):
        self.ends_with(5 << 1 | 1, 1, "tohost: test 5 failed")

    def test_even_is_unsupported(self):
        self.ends_with(0x80002000, 1, "tohost: unsupported value 0x80002000")

    def test_zero_does_nothing(self):
        self.keeps_running(TOHOST, 0, 4)

    def test_high_half_does_nothing(self):
        self.keeps_running(TOHOST + 4, 1, 4)

    def test_wrong_width_is_ignored(self):
        self.keeps_running(TOHOST, 1, 1)
        self.keeps_running(TOHOST, 1, 2)

    def test_reads_back_and_covers_only_eight_bytes(self):
        with self.machine() as q:
            for addr, value in ((TOHOST - 4, 0x11111111), (TOHOST + 4, 0x22222222), (TOHOST + 8, 0x33333333)):
                q.write(addr, value)
            self.assertEqual([q.read(TOHOST + d) for d in (-4, 0, 4, 8)], [0x11111111, 0, 0x22222222, 0x33333333])

    def test_reset_clears_it(self):
        with self.machine() as q:
            q.write(TOHOST + 4, 0x22222222)
            q.reset()
            self.assertEqual(q.read(TOHOST + 4), 0)

    def test_address_must_fit_in_ram(self):
        for bad, why in ((0x70000000, "outside RAM"), (RAM + (16 << 20) - 4, "outside RAM"),
                         (0xfffffffffffffff8, "outside RAM"), (TOHOST + 4, "aligned")):
            p = subprocess.run([str(PREFIX / "bin/qemu-system-riscv32"), "-M", f"bitexact,tohost={bad:#x}", "-display",
                                "none", "-accel", "qtest"], capture_output=True, text=True, timeout=10)
            self.assertEqual(p.returncode, 1, bad)
            self.assertIn(why, p.stderr)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--qemu", type=Path, default=DEFAULT_PREFIX)
    a, rest = ap.parse_known_args()
    PREFIX = a.qemu
    if not (PREFIX / "bin/qemu-system-riscv32").exists():
        print(f"無法量測：找不到 {PREFIX}/bin/qemu-system-riscv32；先跑 scripts/build_qemu.sh", file=sys.stderr)
        sys.exit(2)
    unittest.main(argv=[sys.argv[0], *rest])
