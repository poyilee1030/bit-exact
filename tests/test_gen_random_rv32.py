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
CLOSING = re.compile(r"^(bne gp, x0|blt x0, gp|bltu x0, gp|bge gp, x0), L\d+$")  # 迴圈收尾：唯一可以往回跳的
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
                    if CLOSING.match(line):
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
                elif not CLOSING.match(line):
                    uses += [(name, depth) for name in re.findall(r"\bL\d+\b", line)]
                depth += bool(CLOSING.match(line))
            for name, d in uses:
                self.assertEqual(where[name], d, f"種子 {seed}：{name}")

    def test_reserved_registers_are_never_a_destination(self):
        writes = re.compile(r"^(?!s[bhw] |b(?:eq|ne|lt|ge|ltu|geu|nez) |\.word|fence|e)\S+ (x[234]|sp|gp|tp)\b")
        for seed in SEEDS:
            for line in body(text(seed)):
                if writes.match(line):
                    self.assertRegex(line, r"^(li gp, [0-6]|addi gp, gp, -1)$", f"種子 {seed}")


class StaysInItsMemory(unittest.TestCase):
    def test_loads_and_stores(self):
        """照著程式把每個暫存器「是 random_data 加多少」算出來，每一次存取都要落在 256 個位元組裡
        （外框用的 264 只有「先放回來的位址」那一種寫法能碰）；沒有東西的位址只有故意出錯的那幾條用。"""
        seen = 0
        for seed in SEEDS:
            at, saved, nowhere, prev = {"sp": 0}, {}, set(), ""
            for line in body(text(seed)):
                where = f"種子 {seed}：{line}"
                m = re.match(r"^([ls][bhw]u?) (\w+), (-?\d+)\((\w+)\)$", line)
                if m and m[4] in nowhere:
                    self.assertGreaterEqual(int(m[3]), 0, where)
                elif m:
                    self.assertIn(m[4], at, f"{where} 的位址不知道從哪來")
                    p = at[m[4]] + int(m[3])
                    if p == 264:
                        self.assertRegex(prev, r"^la x\d+, L\d+$", where)
                    else:
                        self.assertGreaterEqual(p, 0, where)
                        self.assertLessEqual(p + gen.WIDTH[m[1]], gen.DATA_BYTES, where)
                    seen += 1
                    if m[1] == "sw":
                        saved = {p: at.get(m[2])}
                # 目的暫存器的新內容：只認得準備位址的那幾種寫法，其他一律當成不知道
                d = re.match(r"^\S+ (\w+)(?:, (.*))?$", line)
                if not d or line.endswith(":") or re.match(r"^(s[bhw]|b\w+|\.word|fence) ?", line):
                    prev = line
                    continue
                rd, rest = d[1], d[2] or ""
                new = None
                if k := re.match(r"^addi \w+, sp, (-?\d+)$", line):
                    new = int(k[1])
                elif k := re.match(r"^la \w+, random_data \+ (-?\d+)$", line):
                    new = int(k[1])
                elif m and m[1] == "lw" and m[4] == "sp":
                    new = saved.get(int(m[3])) if prev.startswith("sw ") else None
                elif (k := re.match(r"^mul (\w+), (\w+), (\w+)$", line)) and k[1] == k[2] and prev == f"li {k[3]}, 1":
                    new = at.get(rd)
                nowhere.discard(rd)
                if line == f"lui {rd}, 0x40000":
                    nowhere.add(rd)
                at.pop(rd, None) if rd != "sp" else None
                if new is not None and rd != "x0":
                    at[rd] = new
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

    def test_zero_weight_csrrw_stays_out_of_mcycle_too(self):
        """挑到 mcycle 時也要用抽中的那一條，不能一律用 csrrw。"""
        kinds = set()
        for seed in range(1, 60):
            text = gen.generate(seed, 300, ["csrrw=0"])
            self.assertNotRegex(text, r"(?m)^ +csrrw ")
            kinds |= set(re.findall(r"(csrr\w+) x\d+, mcycle", text))
        self.assertEqual(kinds, {"csrrs", "csrrc", "csrrwi", "csrrsi", "csrrci"})

    def test_weights_hold_inside_loops_too(self):
        """在迴圈裡又抽到 loop 時會改挑別的，那一次也要照權重：1000 比 1 的指令，不能變成 50 比 1。"""
        w = ["loop=2000", "alu=1000", "fence=1"] + [f"{c}=0" for c in gen.CLASSES if c not in ("loop", "alu", "fence")]
        got = [m for seed in range(1, 101) for m in mnemonics(gen.generate(seed, 300, w))]
        self.assertGreater(got.count("add"), 1000)
        self.assertLess(got.count("fence"), got.count("add") / 200)

    def test_five_different_hot_registers(self):
        for seed in SEEDS:
            self.assertEqual(len(set(gen.Program(seed, 1, gen.parse_weights([])).hot)), 5)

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


SEEDS_1_TO_20 = "dfa4c6cc6628c14b1a0867dfa247a14089d8da91549df12b91c672301399ee9e"

if __name__ == "__main__":
    unittest.main()
