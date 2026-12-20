#!/usr/bin/env python3
"""tests/test_gen_regs.py — 暫存器描述檔（spec/npu_regs.toml）→ C／C++ 共用的標頭檔（scripts/gen_regs.py）。

描述檔有錯（欄位重疊、位址重複、沒對齊、超出區塊、未知的讀寫屬性、重置值落在欄位外、名字重複）時要拒收，
說出是哪一個暫存器、哪一個欄位；產生的標頭檔要能被 C、C++ 與 RV32 的交叉編譯器編譯。
結束碼：0 = 全過、1 = 有失敗。
"""
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GEN = ROOT / "scripts" / "gen_regs.py"
SPEC = ROOT / "spec" / "npu_regs.toml"
HEADER = ROOT / "include" / "bitexact" / "npu" / "regs.h"

GOOD = textwrap.dedent('''
    [block]
    name = "DEV"
    base = 0x10010000
    size = 0x100
    desc = "測試用的裝置"

    [[registers]]
    name = "CTRL"
    offset = 0x0
    desc = "控制"
    fields = [
      { name = "START", lsb = 0, width = 1, access = "w1p", reset = 0, desc = "寫 1 啟動" },
      { name = "IRQ_EN", lsb = 1, width = 1, access = "rw", reset = 1, desc = "中斷致能" },
    ]

    [[registers]]
    name = "STATUS"
    offset = 0x4
    desc = "狀態"
    fields = [
      { name = "BUSY", lsb = 0, width = 1, access = "ro", reset = 0, desc = "忙碌" },
      { name = "DONE", lsb = 1, width = 1, access = "w1c", reset = 0, desc = "完成" },
      { name = "CODE", lsb = 8, width = 8, access = "ro", reset = 0, desc = "代碼" },
    ]

    [[enums]]
    name = "ERR"
    desc = "錯誤碼"
    values = [
      { name = "NONE", value = 0, desc = "沒有錯誤" },
      { name = "BAD", value = 3, desc = "壞了" },
    ]
''')


def run(spec_text, *extra):
    with tempfile.TemporaryDirectory() as d:
        spec = Path(d) / "x.toml"
        spec.write_text(spec_text, encoding="utf-8")
        out = Path(d) / "x.h"
        p = subprocess.run([sys.executable, str(GEN), str(spec), str(out), *extra], capture_output=True, text=True)
        header = out.read_text(encoding="utf-8") if out.exists() else ""
        return p.returncode, p.stdout + p.stderr, header


class Generate(unittest.TestCase):
    def test_macros(self):
        rc, msg, h = run(GOOD)
        self.assertEqual(rc, 0, msg)
        for line in [
            "#define DEV_BASE_ADDR 0x10010000u",
            "#define DEV_SIZE 0x00000100u",
            "#define DEV_CTRL_OFFSET 0x000u",
            "#define DEV_CTRL_RESET 0x00000002u",
            "#define DEV_CTRL_START_SHIFT 0u",
            "#define DEV_CTRL_START_MASK 0x00000001u",
            "#define DEV_STATUS_CODE_SHIFT 8u",
            "#define DEV_STATUS_CODE_MASK 0x0000ff00u",
            "#define DEV_STATUS_CODE_WIDTH 8u",
            "#define DEV_CTRL_RW_MASK 0x00000002u",
            "#define DEV_CTRL_W1P_MASK 0x00000001u",
            "#define DEV_STATUS_W1C_MASK 0x00000002u",
            "#define DEV_STATUS_RO_MASK 0x0000ff01u",
            "#define DEV_ERR_BAD 3u",
        ]:
            self.assertIn(line, h)
        self.assertIn("X(CTRL, 0x000u, 0x00000002u, 0x00000002u, 0x00000000u, 0x00000001u)", h)
        self.assertIn("產生的檔案", h)

    def test_same_input_same_output(self):
        first = run(GOOD)[2]
        self.assertTrue(first)
        self.assertEqual(first, run(GOOD)[2])


class Reject(unittest.TestCase):
    def check(self, spec_text, *words):
        rc, msg, h = run(spec_text)
        self.assertEqual(rc, 1, msg)
        self.assertEqual(h, "", "拒收時不寫檔")
        for w in words:
            self.assertIn(w, msg)

    def test_overlapping_fields(self):
        self.check(GOOD.replace('name = "CODE", lsb = 8', 'name = "CODE", lsb = 1'), "STATUS", "CODE", "重疊")

    def test_duplicate_offset(self):
        self.check(GOOD.replace("offset = 0x4", "offset = 0x0"), "STATUS", "位址")

    def test_misaligned_offset(self):
        self.check(GOOD.replace("offset = 0x4", "offset = 0x6"), "STATUS", "對齊")

    def test_offset_outside_block(self):
        self.check(GOOD.replace("offset = 0x4", "offset = 0x100"), "STATUS", "超出")

    def test_field_beyond_32_bits(self):
        self.check(GOOD.replace('name = "CODE", lsb = 8, width = 8', 'name = "CODE", lsb = 28, width = 8'),
                   "CODE", "32")

    def test_unknown_access(self):
        self.check(GOOD.replace('access = "rw"', 'access = "wo"'), "IRQ_EN", "wo")

    def test_reset_does_not_fit_field(self):
        self.check(GOOD.replace('access = "rw", reset = 1', 'access = "rw", reset = 2'), "IRQ_EN", "重置值")

    def test_duplicate_names(self):
        self.check(GOOD.replace('name = "STATUS"', 'name = "CTRL"'), "CTRL", "重複")
        self.check(GOOD.replace('name = "BAD", value = 3', 'name = "NONE", value = 3'), "NONE", "重複")

    def test_bad_identifier(self):
        self.check(GOOD.replace('name = "BUSY"', 'name = "busy flag"'), "busy flag")


    def test_macro_names_that_collide(self):
        # 欄位叫 RW：NPU_CTRL_RW_MASK 會和暫存器的 rw 遮罩同名
        self.check(GOOD.replace('name = "IRQ_EN"', 'name = "RW"'), "DEV_CTRL_RW_MASK", "重複")
        # 列舉 CTRL 的值 OFFSET：DEV_CTRL_OFFSET 和暫存器的位址同名
        self.check(GOOD.replace('name = "ERR"', 'name = "CTRL"').replace('name = "BAD"', 'name = "OFFSET"'),
                   "DEV_CTRL_OFFSET", "重複")

    def test_desc_that_would_break_the_header(self):
        self.check(GOOD.replace('desc = "控制"', 'desc = "第一行\\n第二行"'), "CTRL", "換行")
        self.check(GOOD.replace('desc = "控制"', 'desc = "結尾是反斜線\\\\"'), "CTRL", "反斜線")

    def test_wrong_toml_shapes(self):
        self.check(GOOD.replace("[[registers]]", "[registers]", 1).split("[[registers]]")[0], "registers")
        broken = GOOD.replace('fields = [\n  { name = "START"', 'fields = [ 1,\n  { name = "START"')
        self.assertNotEqual(broken, GOOD)
        self.check(broken, "CTRL", "fields")

    def test_block_size_fits_32_bits(self):
        self.check(GOOD.replace("base = 0x10010000", "base = 0").replace("size = 0x100", "size = 0x100000000"), "size")


class Repository(unittest.TestCase):
    def test_committed_header_is_fresh(self):
        p = subprocess.run([sys.executable, str(GEN), str(SPEC), str(HEADER), "--check"],
                           capture_output=True, text=True)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)

    def test_check_detects_stale(self):
        with tempfile.TemporaryDirectory() as d:
            stale = Path(d) / "regs.h"
            stale.write_text("// 舊的\n", encoding="utf-8")
            p = subprocess.run([sys.executable, str(GEN), str(SPEC), str(stale), "--check"],
                               capture_output=True, text=True)
            self.assertEqual(p.returncode, 1)
            self.assertEqual(stale.read_text(encoding="utf-8"), "// 舊的\n", "--check 不寫檔")

    def test_compiles_as_c_cpp_and_rv32(self):
        """同一份標頭給模擬器（C++20）、主機的 C、RV32 韌體（Phase 5）用：三種編譯都要過，值也要對。"""
        src = textwrap.dedent('''
            #include "bitexact/npu/regs.h"
            #ifdef __cplusplus
            #define _Static_assert static_assert
            #endif
            _Static_assert(NPU_CTRL_OFFSET == 0x010u, "CTRL");
            _Static_assert((NPU_STATUS_DONE_MASK & NPU_STATUS_W1C_MASK) != 0u, "DONE 是寫 1 清除");
            #define COUNT(name, off, reset, rw, w1c, w1p) + 1
            _Static_assert(0 NPU_REGISTER_LIST(COUNT) >= 10, "暫存器表");
            int npu_regs_compiled(void) { return (int)NPU_ID_RESET; }
        ''')
        # 主機的 C 與 C++ 編譯器用找得到的那一個（回歸可能只裝了 gcc 或只裝了 clang）；RV32 的一定要有。
        c_cc = next((c for c in ("gcc", "clang") if shutil.which(c)), "gcc")
        cxx = next((c for c in ("g++", "clang++") if shutil.which(c)), "g++")
        compilers = [(c_cc, ["-std=c11", "-x", "c"]), (cxx, ["-std=c++20", "-x", "c++"]),
                     ("riscv64-unknown-elf-gcc", ["-std=c11", "-x", "c", "-march=rv32im_zicsr", "-mabi=ilp32",
                                                  "-ffreestanding"])]
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "use_regs.txt"
            f.write_text(src, encoding="utf-8")
            for cc, flags in compilers:
                if shutil.which(cc) is None:
                    self.fail(f"找不到 {cc}（環境檢查應該先擋下）")
                p = subprocess.run([cc, *flags, "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-I", str(ROOT / "include"),
                                    "-c", str(f), "-o", str(Path(d) / "o.o")], capture_output=True, text=True)
                self.assertEqual(p.returncode, 0, f"{cc}：{p.stderr}")


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False).result.wasSuccessful() else 1)
