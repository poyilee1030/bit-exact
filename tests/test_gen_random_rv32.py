#!/usr/bin/env python3
"""tests/test_gen_random_rv32.py — 隨機指令產生器（scripts/gen_random_rv32.py，Step 27）的約束真的成立嗎。

直接讀產生出來的組語檢查：同一個種子相同、記憶體只碰保留區、一定會結束、權重有效、特別的值夠多。
最後把 1,000 個種子的程式真的組譯一次。
用法：python3 tests/test_gen_random_rv32.py　結束碼：0 = 全過、1 = 有沒過的。
"""
import hashlib
import re
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import gen_random_rv32 as gen  # noqa: E402

TOOL = ROOT / "scripts" / "gen_random_rv32.py"
SEEDS = range(1, 1001)
TEXTS = {}


def text(seed):
    if seed not in TEXTS:
        TEXTS[seed] = gen.generate(seed)
    return TEXTS[seed]


def body(s):
    """RANDOM_BEGIN 與 RANDOM_END 之間的行（標籤與指令），去掉縮排。"""
    lines = [line.strip() for line in s.splitlines()]
    return lines[lines.index("RANDOM_BEGIN") + 1:lines.index("RANDOM_END")]


def mnemonics(s):
    return [line.split()[0] for line in body(s) if not line.endswith(":")]


class Reproducible(unittest.TestCase):
    def test_same_seed_same_bytes(self):
        run = lambda seed: subprocess.run([sys.executable, str(TOOL), "--seed", str(seed)],  # noqa: E731
                                          capture_output=True, check=True).stdout
        self.assertEqual(run(7), run(7))
        self.assertNotEqual(run(7), run(8))

    def test_same_programs_on_every_machine(self):
        """種子 1–20 的內容取雜湊、寫死在這裡：本機、CI、任何版本的 Python 都要產生同一批程式。
        改了產生器或權重就會變：重算一次、連同改動一起入庫，讓人看得到「舊的種子不再代表同一支程式」。"""
        s = "".join(text(seed) for seed in range(1, 21))
        self.assertEqual(hashlib.sha256(s.encode()).hexdigest(), SEEDS_1_TO_20)


class AlwaysTerminates(unittest.TestCase):
    def test_every_jump_is_forward_or_a_counted_loop(self):
        for seed in SEEDS:
            lines = body(text(seed))
            at = {line[:-1]: i for i, line in enumerate(lines) if line.endswith(":")}
            for i, line in enumerate(lines):
                for name in re.findall(r"\bL\d+\b", line):
                    if line.startswith("bnez gp"):
                        self.assertLess(at[name], i, line)
                        self.assertEqual(lines[i - 1], "addi gp, gp, -1", f"種子 {seed}")
                    elif not line.endswith(":"):
                        self.assertGreater(at[name], i, f"種子 {seed}：{line}")

    def test_no_jump_crosses_a_loop_edge(self):
        """從外面跳進迴圈，gp 就沒有設好；從裡面跳出去沒關係，但產生器也不做。"""
        for seed in SEEDS:
            depth, where, uses = 0, {}, []
            for line in body(text(seed)):
                depth += line.startswith("li gp,")
                if line.endswith(":"):
                    where[line[:-1]] = depth
                elif not line.startswith("bnez gp"):
                    uses += [(name, depth) for name in re.findall(r"\bL\d+\b", line)]
                depth += line.startswith("bnez gp")
            for name, d in uses:
                self.assertEqual(where[name], d, f"種子 {seed}：{name}")

    def test_reserved_registers_are_never_a_destination(self):
        writes = re.compile(r"^(?!s[bhw] |b(?:eq|ne|lt|ge|ltu|geu|nez) |\.word|fence|e)\S+ (x[234]|sp|gp|tp)\b")
        for seed in SEEDS:
            for line in body(text(seed)):
                if writes.match(line):
                    self.assertRegex(line, r"^(li gp, [1-6]|addi gp, gp, -1)$", f"種子 {seed}")


class StaysInItsMemory(unittest.TestCase):
    def test_loads_and_stores(self):
        """位址只有兩種寫法：sp 加位移，或先 addi 算進暫存器再加位移。兩種都要落在 256 個位元組裡。"""
        seen = 0
        for seed in SEEDS:
            prev = ""
            for line in body(text(seed)):
                m = re.match(r"^([ls][bhw]u?) \S+ (-?\d+)\((\w+)\)$", line)
                if m:
                    offset, base = int(m[2]), 0
                    if m[3] != "sp":
                        a = re.match(rf"^addi {m[3]}, sp, (-?\d+)$", prev)
                        self.assertIsNotNone(a, f"種子 {seed}：{line} 的位址不知道從哪來")
                        base = int(a[1])
                    at = base + offset
                    self.assertGreaterEqual(at, 0, f"種子 {seed}：{line}")
                    self.assertLessEqual(at + gen.WIDTH[m[1]], gen.DATA_BYTES, f"種子 {seed}：{line}")
                    seen += 1
                prev = line
        self.assertGreater(seen, 10000)


class Weights(unittest.TestCase):
    def test_zero_weight_never_appears(self):
        for seed in range(1, 101):
            got = set(mnemonics(gen.generate(seed, 300, ["sra=0", "muldiv=0", "exception=0"])))
            self.assertFalse(got & {"sra", "mul", "mulh", "mulhsu", "mulhu", "div", "divu", "rem", "remu",
                                    "ecall", "ebreak", ".word"})

    def test_single_instruction_overrides_its_class(self):
        got = set(mnemonics(gen.generate(1, 300, ["mulh=7", "muldiv=0"])))
        self.assertIn("mulh", got)
        self.assertNotIn("mul", got)

    def test_default_covers_every_instruction(self):
        """預設的權重：100 個種子合起來，每一條指令都出現過。"""
        got = set()
        for seed in range(1, 101):
            got |= set(mnemonics(text(seed)))
        want = {n for _, names in gen.CLASSES.values() for n in names if "-" not in n} - {"loop", "illegal"}
        self.assertEqual(want - got, set())

    def test_bad_arguments(self):
        for args in (["--weight", "nosuch=1"], ["--weight", "sra"], ["--weight", "sra=-1"], ["--length", "0"],
                     [f"--weight={c}=0" for c in gen.CLASSES if c != "loop"]):
            r = subprocess.run([sys.executable, str(TOOL), "--seed", "1", *args], capture_output=True, text=True)
            self.assertEqual(r.returncode, 2, args)
            self.assertIn("gen_random_rv32", r.stderr)


class SpecialValues(unittest.TestCase):
    def test_boundary_values_are_common(self):
        """0、−1、最小的負數：平均分布的亂數，每個值出現的機會是 2 的 −32 次方。"""
        values = [int(m, 16) for seed in range(1, 101) for m in re.findall(r"li x\d+, (0x[0-9a-f]+)", text(seed))]
        for v in (0x80000000, 0xFFFFFFFF, 0):
            self.assertGreater(values.count(v) / len(values), 0.01, hex(v))


class Assembles(unittest.TestCase):
    def test_a_thousand_programs(self):
        with tempfile.TemporaryDirectory() as d:
            def one(seed):
                p = Path(d) / f"{seed}.S"
                p.write_text(text(seed), encoding="utf-8")
                r = subprocess.run(["riscv64-unknown-elf-gcc", "-march=rv32im_zicsr_zifencei", "-mabi=ilp32", "-nostdlib",
                                    "-nostartfiles", f"-I{ROOT}/test/asm", "-T", f"{ROOT}/test/asm/elf_sample.ld",
                                    str(p), "-o", str(p.with_suffix(".elf"))], capture_output=True, text=True)
                p.with_suffix(".elf").unlink(missing_ok=True)
                return seed, r.returncode, r.stderr
            with ThreadPoolExecutor(8) as pool:
                for seed, rc, err in pool.map(one, SEEDS):
                    self.assertEqual(rc, 0, f"種子 {seed}：{err[:400]}")


SEEDS_1_TO_20 = "26bc408aef4df224bc1c7bdc5aa12b804be15c17d1cdbcd2b5a052a16715b104"

if __name__ == "__main__":
    unittest.main()
