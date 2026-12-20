#!/usr/bin/env python3
"""scripts/diff_trace.py 的測試。不需要 Spike：兩份紀錄都是手寫的。

紀錄行的格式照 Spike（54903acfd2）--log-commits 實際印出來的樣子。
跑法：python3 tests/test_diff_trace.py（結束碼 0 = 全過）。
"""
import importlib.util
import io
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
SCRIPT = ROOT / "scripts" / "diff_trace.py"
spec = importlib.util.spec_from_file_location("diff_trace", SCRIPT)
dt = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dt)

ENTRY = 0x80000000


def _normalize_list(entries, entry, tohost):
    return dt.normalize(entries, entry, tohost)[0]


dt.normalize_list = _normalize_list
TOHOST = 0x80001000
BOOT = [  # Spike 開機 ROM 的 5 條（本模型沒有）
    "core   0: 3 0x00001000 (0x00000297) x5  0x00001000",
    "core   0: 3 0x00001004 (0x02028593) x11 0x00001020",
    "core   0: 3 0x00001008 (0xf1402573) x10 0x00000000",
    "core   0: 3 0x0000100c (0x0182a283) x5  0x80000000 mem 0x00001018",
    "core   0: 3 0x00001010 (0x00028067)",
]


def body(n, override=None):
    """n 條 addi，第 i 條（從 1 數）寫 x5 = i；最後一條 sw 寫 tohost = 1。override：{i: 行}。"""
    lines = []
    for i in range(1, n):
        lines.append("core   0: 3 0x%08x (0x00128293) x5  0x%08x" % (ENTRY + 4 * (i - 1), i))
    lines.append("core   0: 3 0x%08x (0xfc3f2223) mem 0x%08x 0x00000001" % (ENTRY + 4 * (n - 1), TOHOST))
    for i, line in (override or {}).items():
        lines[i - 1] = line
    return lines


def run_cli(ours, ref, *extra):
    with tempfile.TemporaryDirectory() as d:
        a = pathlib.Path(d) / "ours.log"
        b = pathlib.Path(d) / "ref.log"
        a.write_text("\n".join(ours) + "\n")
        b.write_text("\n".join(ref) + "\n")
        p = subprocess.run(
            [sys.executable, str(SCRIPT), "--ours", str(a), "--ref", str(b),
             "--entry", hex(ENTRY), "--tohost", hex(TOHOST), *extra],
            capture_output=True, text=True)
        return p.returncode, p.stdout + p.stderr


class ParseLine(unittest.TestCase):
    def test_register_csr_and_memory(self):
        e = dt.parse_line("core   0: 3 0x800002ac (0x34052573) x10 0x0bad0000 c832_mscratch 0x0badbeef")
        self.assertEqual((e.pc, e.insn), (0x800002ac, 0x34052573))
        self.assertEqual(e.regs, {10: 0x0bad0000})
        self.assertEqual(e.csrs, {832: 0x0badbeef})
        self.assertIsNone(e.mem)

    def test_load_has_no_value_store_has_one(self):
        load = dt.parse_line("core   0: 3 0x800001ac (0x00012703) x14 0x00aa00aa mem 0x80002000")
        self.assertEqual(load.mem, (0x80002000, None))
        store = dt.parse_line("core   0: 3 0x800001a4 (0x00110023) mem 0x80002000 0xaa")
        self.assertEqual(store.mem, (0x80002000, 0xaa))

    def test_other_lines_are_not_commits(self):
        self.assertIsNone(dt.parse_line("*** FAILED *** (tohost = 3)"))
        self.assertIsNone(dt.parse_line(""))

    def test_broken_commit_line_is_an_error(self):
        with self.assertRaises(dt.TraceError):
            dt.parse_line("core   0: 3 0x80000000 (0x00000013) x5 banana")


class Normalize(unittest.TestCase):
    def entries(self, lines):
        return [dt.parse_line(l) for l in lines]

    def test_skips_until_entry_and_cuts_after_tohost(self):
        trailing = ["core   0: 3 0x80000044 (0x00001f17) x30 0x80001044"]
        got = dt.normalize_list(self.entries(BOOT + body(3) + trailing), ENTRY, TOHOST)
        self.assertEqual([e.pc for e in got], [ENTRY, ENTRY + 4, ENTRY + 8])

    def test_missing_entry_is_an_error(self):
        with self.assertRaises(dt.TraceError):
            dt.normalize_list(self.entries(BOOT), ENTRY, TOHOST)

    def test_drops_x0(self):
        e = dt.Entry(ENTRY, 0x00000013, regs={0: 0, 5: 1})
        self.assertEqual(dt.normalize_list([e], ENTRY, TOHOST)[0].regs, {5: 1})

    def test_csr_writes_are_all_compared(self):
        e = dt.parse_line("core   0: 3 0x80000000 (0x30200073) c768_mstatus 0x00001880 "
                          "c784_mstatush 0x00000000")
        self.assertEqual(dt.normalize_list([e], ENTRY, TOHOST)[0].csrs, {768: 0x1880, 784: 0})

    def test_counter_writes_from_a_register_are_compared(self):
        # csrw minstret, t0（csrrw x0, minstret, t0 = 0xb0229073）：寫進去的值來自暫存器，照樣比。
        e = dt.parse_line("core   0: 3 0x80000000 (0xb0229073) c2818_minstret 0xffffffff")
        self.assertEqual(dt.normalize_list([e], ENTRY, TOHOST)[0].csrs, {2818: 0xffffffff})
        # csrwi minstret, 0（csrrwi = 0xb0205073）也是。
        e = dt.parse_line("core   0: 3 0x80000000 (0xb0205073) c2818_minstret 0x00000000")
        self.assertEqual(dt.normalize_list([e], ENTRY, TOHOST)[0].csrs, {2818: 0})
        # csrs minstret, t0（csrrs = 0xb022a073）：結果和舊值有關，不比。
        e = dt.parse_line("core   0: 3 0x80000000 (0xb022a073) c2818_minstret 0x00000123")
        self.assertEqual(dt.normalize_list([e], ENTRY, TOHOST)[0].csrs, {2818: dt.IGNORED})

    def test_implementation_ids_are_not_compared(self):
        # csrr x10, marchid（0xf1202573）：Spike 讀到 5（登記給 Spike 的編號）。mhartid（0xf1402573）照樣比。
        e = dt.parse_line("core   0: 3 0x80000000 (0xf1202573) x10 0x00000005")
        self.assertEqual(dt.normalize_list([e], ENTRY, TOHOST)[0].regs, {10: dt.IGNORED})
        e = dt.parse_line("core   0: 3 0x80000000 (0xf1402573) x10 0x00000000")
        self.assertEqual(dt.normalize_list([e], ENTRY, TOHOST)[0].regs, {10: 0})

    def test_counter_reads_are_not_compared(self):
        # csrr x10, mcycle（0xb0002573）：值和開機 ROM 跑了幾條有關，兩邊不會一樣。
        e = dt.parse_line("core   0: 3 0x80000000 (0xb0002573) x10 0x00000123")
        got = dt.normalize_list([e], ENTRY, TOHOST)
        self.assertEqual(got[0].regs, {10: dt.IGNORED})
        # 一般的 CSR 讀（mscratch）照樣比。
        e = dt.parse_line("core   0: 3 0x80000000 (0x34002573) x10 0x00000123")
        self.assertEqual(dt.normalize_list([e], ENTRY, TOHOST)[0].regs, {10: 0x123})


class Cli(unittest.TestCase):
    def test_identical_after_normalization(self):
        rc, out = run_cli(body(100), BOOT + body(100))
        self.assertEqual(rc, 0, out)
        self.assertIn("相同", out)
        self.assertIn("100 條", out)

    def test_register_difference_at_57(self):
        bad = "core   0: 3 0x%08x (0x00128293) x5  0x%08x" % (ENTRY + 4 * 56, 0xdead)
        rc, out = run_cli(body(100, {57: bad}), BOOT + body(100))
        self.assertEqual(rc, 1, out)
        for want in ("第 57 條", "0x800000e0", "x5", "0x0000dead", "0x00000039"):
            self.assertIn(want, out)

    def test_pc_difference(self):
        bad = "core   0: 3 0x80000400 (0x00128293) x5  0x0000000a"
        rc, out = run_cli(body(20, {10: bad}), BOOT + body(20))
        self.assertEqual(rc, 1, out)
        self.assertIn("第 10 條", out)
        self.assertIn("pc", out)

    def test_memory_difference(self):
        bad = "core   0: 3 0x80000010 (0x00552023) mem 0x80002000 0x00000006"
        good = "core   0: 3 0x80000010 (0x00552023) mem 0x80002000 0x00000005"
        rc, out = run_cli(body(10, {5: bad}), BOOT + body(10, {5: good}))
        self.assertEqual(rc, 1, out)
        self.assertIn("第 5 條", out)
        self.assertIn("記憶體", out)

    def test_ours_ends_early(self):
        rc, out = run_cli(body(100)[:40], BOOT + body(100))
        self.assertEqual(rc, 1, out)
        self.assertIn("本模型在第 40 條之後就沒有了", out)
        self.assertIn("0x800000a0", out)  # Spike 的第 41 條

    def test_reference_ends_early(self):
        rc, out = run_cli(body(100), BOOT + body(100)[:30])
        self.assertEqual(rc, 1, out)
        self.assertIn("Spike 在第 30 條之後就沒有了", out)

    def test_counter_read_difference_is_ignored(self):
        ours = body(10, {3: "core   0: 3 0x80000008 (0xb0002573) x10 0x00000002"})
        ref = body(10, {3: "core   0: 3 0x80000008 (0xb0002573) x10 0x00000007"})
        rc, out = run_cli(ours, BOOT + ref)
        self.assertEqual(rc, 0, out)

    def test_both_hit_the_step_limit(self):
        # 兩邊都沒寫 tohost（跑到上限）：Spike 的上限包含開機 ROM，所以它少 5 條。比到較短的一邊為止。
        loop = body(200)[:-1]
        rc, out = run_cli(loop[:150], BOOT + loop[:145])
        self.assertEqual(rc, 0, out)
        self.assertIn("前 145 條", out)
        self.assertIn("都沒有寫 tohost", out)

    def test_both_hit_the_limit_but_differ_before_it(self):
        loop = body(200)[:-1]
        bad = "core   0: 3 0x80000020 (0x00128293) x5  0x0000beef"
        rc, out = run_cli(loop[:150], BOOT + loop[:8] + [bad] + loop[9:145])
        self.assertEqual(rc, 1, out)
        self.assertIn("第 9 條", out)

    def test_unreadable_file_is_exit_2(self):
        p = subprocess.run([sys.executable, str(SCRIPT), "--ours", "/nonexistent", "--ref",
                            "/nonexistent", "--entry", "0x80000000", "--tohost", "0x80001000"],
                           capture_output=True, text=True)
        self.assertEqual(p.returncode, 2)

    def test_missing_entry_is_exit_2(self):
        rc, out = run_cli(body(5), BOOT)
        self.assertEqual(rc, 2, out)
        self.assertIn("入口", out)


if __name__ == "__main__":
    unittest.main(verbosity=1)
