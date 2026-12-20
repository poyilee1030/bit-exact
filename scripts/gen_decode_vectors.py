#!/usr/bin/env python3
"""scripts/gen_decode_vectors.py — 產生解碼器的標準答案：test/vectors/decode.txt。

標準答案從組譯器來，不從我們自己的解碼器來（ROADMAP 測試規則）：
  1. 這支腳本寫出一份涵蓋 RV32IM + Zicsr + Zifencei 每一條指令的組語（多組運算元、立即數的邊界）。
  2. 交給 riscv64-unknown-elf-as 組譯，再用 riscv64-unknown-elf-objdump 反組譯。
  3. 把 objdump 印出的「指令字 → 助憶符、暫存器、立即數」轉成一行一筆的表。

C++ 的 test/test_decode.cpp 讀這張表，逐筆比對 decode() 的結果。

objdump 參數 -M numeric,no-aliases：暫存器印成 x0–x31（不用 a0、sp 這種別名），
也不把 addi x0,x0,0 印成 nop 這種虛擬指令，助憶符就是真正的那一條指令。

用法：scripts/gen_decode_vectors.py [輸出檔]   （預設 test/vectors/decode.txt）
結束碼：0 = 成功、1 = 解析失敗（objdump 的輸出和預期格式不同）、2 = 工具不在或做不到。
"""

from __future__ import annotations

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
AS = "riscv64-unknown-elf-as"
OBJDUMP = "riscv64-unknown-elf-objdump"
MARCH = "rv32im_zicsr_zifencei"

# objdump 對認得的 CSR 印名稱、不認得的印數字。名稱 → 位址照 RISC-V 特權規格的 CSR 表。
CSR_NUM = {
    "ustatus": 0x000, "fflags": 0x001, "mstatus": 0x300, "misa": 0x301, "mie": 0x304,
    "mtvec": 0x305, "mscratch": 0x340, "mepc": 0x341, "mcause": 0x342, "mtval": 0x343,
    "mip": 0x344, "mcycle": 0xB00, "minstret": 0xB02, "mcycleh": 0xB80, "minstreth": 0xB82,
    "cycle": 0xC00, "mvendorid": 0xF11, "marchid": 0xF12, "mimpid": 0xF13, "mhartid": 0xF14,
}

REGS = ["x0", "x1", "x2", "x15", "x31"]
R_OPS = ["add", "sub", "sll", "slt", "sltu", "xor", "srl", "sra", "or", "and",
         "mul", "mulh", "mulhsu", "mulhu", "div", "divu", "rem", "remu"]  # 第二行是 M 擴充（Step 8）
I_OPS = ["addi", "slti", "sltiu", "xori", "ori", "andi"]
SHIFT_OPS = ["slli", "srli", "srai"]
LOADS = ["lb", "lh", "lw", "lbu", "lhu"]
STORES = ["sb", "sh", "sw"]
BRANCHES = ["beq", "bne", "blt", "bge", "bltu", "bgeu"]
CSR_REG = ["csrrw", "csrrs", "csrrc"]
CSR_IMM = ["csrrwi", "csrrsi", "csrrci"]

# 12 位元有號立即數的邊界：0、±1、最大、最小，以及每一個位元單獨為 1。
IMM12 = sorted({0, 1, -1, 2047, -2048, 0x555, -0x556} | {1 << k for k in range(11)})
# B 格式：偶數、範圍 [-4096, 4094]；每一個位元單獨為 1，加上兩端。
B_OFFS = [1 << k for k in range(1, 12)] + [-4096, -2, 4094]
# J 格式：偶數、範圍 [-2^20, 2^20 - 2]。
J_OFFS = [1 << k for k in range(1, 20)] + [-(1 << 20), -2, (1 << 20) - 2]
U_IMM = [0, 1, 0x12345, 0x7FFFF, 0x80000, 0xFFFFF]
CSRS = [0x300, 0x301, 0x305, 0x341, 0x342, 0x343, 0xF14, 0xB00, 0xB80, 0x7C0, 0xFFF]


def rel(off: int) -> str:
    """相對於目前位址的目標：.+N 或 .-N。"""
    return f".+{off}" if off >= 0 else f".{off}"


def asm_source() -> str:
    lines = [".option norelax", ".text"]
    for op in R_OPS:
        for rd, rs1, rs2 in [("x1", "x2", "x3"), ("x31", "x0", "x31"), ("x0", "x31", "x1"), ("x15", "x15", "x15")]:
            lines.append(f"{op} {rd}, {rs1}, {rs2}")
    for op in I_OPS:
        for imm in IMM12:
            lines.append(f"{op} x5, x6, {imm}")
        lines.append(f"{op} x0, x31, 7")
        lines.append(f"{op} x31, x0, -7")
    for op in SHIFT_OPS:
        for sh in [0, 1, 15, 31]:
            lines.append(f"{op} x7, x8, {sh}")
    for op in LOADS:
        for imm in [0, -1, 2047, -2048, 4]:
            lines.append(f"{op} x9, {imm}(x10)")
        lines.append(f"{op} x0, 0(x31)")
    for op in STORES:
        for imm in IMM12:
            lines.append(f"{op} x11, {imm}(x12)")
        lines.append(f"{op} x31, 0(x0)")
    for op in BRANCHES:
        for off in B_OFFS:
            lines.append(f"{op} x13, x14, {rel(off)}")
        lines.append(f"{op} x0, x31, {rel(8)}")
    for off in J_OFFS:
        lines.append(f"jal x1, {rel(off)}")
    lines.append(f"jal x0, {rel(-8)}")
    for imm in [0, 4, -1, 2047, -2048]:
        lines.append(f"jalr x1, {imm}(x2)")
    lines.append("jalr x0, 0(x1)")
    for op in ["lui", "auipc"]:
        for imm in U_IMM:
            lines.append(f"{op} x16, {imm:#x}")
        lines.append(f"{op} x0, 0x1")
    lines += ["fence", "fence rw, w", "fence i, o", "fence iorw, iorw", "fence.i", "ecall", "ebreak", "mret", "wfi"]
    for op in CSR_REG:
        for csr in CSRS:
            lines.append(f"{op} x17, {csr:#x}, x18")
        lines.append(f"{op} x0, 0x300, x0")
    for op in CSR_IMM:
        for csr in CSRS:
            lines.append(f"{op} x19, {csr:#x}, 31")
        lines.append(f"{op} x0, 0x340, 0")
    return "\n".join(lines) + "\n"


def reg(s: str) -> int:
    m = re.fullmatch(r"x(\d+)", s.strip())
    if not m:
        raise ValueError(f"不是 xN 形式的暫存器：{s!r}")
    return int(m.group(1))


def num(s: str) -> int:
    return int(s.strip(), 0)


def to_s32(v: int) -> int:
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def fence_bits(s: str) -> int:
    """fence 的 pred／succ 字串（例如 iorw）→ 4 個位元：i=8 o=4 r=2 w=1。"""
    return sum({"i": 8, "o": 4, "r": 2, "w": 1}[c] for c in s.strip())


def csr_value(s: str) -> int:
    s = s.strip()
    if s in CSR_NUM:
        return CSR_NUM[s]
    return num(s)


def parse(pc: int, word: int, mnem: str, ops: str) -> dict:
    """把 objdump 的一行轉成欄位。每個分支只取那種格式有意義的欄位。"""
    a = [x.strip() for x in ops.split(",")] if ops else []
    f: dict[str, int] = {}
    if mnem in R_OPS:
        f.update(rd=reg(a[0]), rs1=reg(a[1]), rs2=reg(a[2]))
    elif mnem in I_OPS or mnem in SHIFT_OPS:
        f.update(rd=reg(a[0]), rs1=reg(a[1]), imm=num(a[2]))
    elif mnem in LOADS or mnem == "jalr":
        m = re.fullmatch(r"(-?\w+)\((x\d+)\)", a[1])
        f.update(rd=reg(a[0]), rs1=reg(m.group(2)), imm=num(m.group(1)))
    elif mnem in STORES:
        m = re.fullmatch(r"(-?\w+)\((x\d+)\)", a[1])
        f.update(rs2=reg(a[0]), rs1=reg(m.group(2)), imm=num(m.group(1)))
    elif mnem in BRANCHES:
        target = int(a[2].split()[0], 16)  # objdump 印的是絕對位址（十六進位、沒有 0x）
        f.update(rs1=reg(a[0]), rs2=reg(a[1]), imm=to_s32(target - pc))
    elif mnem == "jal":
        target = int(a[1].split()[0], 16)
        f.update(rd=reg(a[0]), imm=to_s32(target - pc))
    elif mnem in ("lui", "auipc"):
        f.update(rd=reg(a[0]), imm=to_s32(num(a[1]) << 12))  # 欄位存「已經左移 12 位」的值
    elif mnem == "fence":
        pred, succ = (a if a else ["iorw", "iorw"])
        f.update(imm=(fence_bits(pred) << 4) | fence_bits(succ))
    elif mnem in ("fence.i", "ecall", "ebreak", "mret", "wfi"):
        pass
    elif mnem in CSR_REG:
        f.update(rd=reg(a[0]), csr=csr_value(a[1]), rs1=reg(a[2]))
    elif mnem in CSR_IMM:
        f.update(rd=reg(a[0]), csr=csr_value(a[1]), imm=num(a[2]))  # imm 是 5 位元的 zimm
    else:
        raise ValueError(f"不認得的助憶符：{mnem}")
    return f


def main(argv: list[str]) -> int:
    out = Path(argv[0]) if argv else ROOT / "test" / "vectors" / "decode.txt"
    for t in (AS, OBJDUMP):
        if shutil.which(t) is None:
            print(f"無法產生：找不到 {t}（見 docs/setup.md）", file=sys.stderr)
            return 2
    with tempfile.TemporaryDirectory() as tmp:
        src, obj = Path(tmp) / "all.S", Path(tmp) / "all.o"
        src.write_text(asm_source(), encoding="utf-8")
        # 組譯或反組譯失敗代表這套工具鏈做不到（例如太舊、不認得 -march），不是解析失敗：回 2。
        try:
            subprocess.run([AS, f"-march={MARCH}", "-mabi=ilp32", "-o", str(obj), str(src)],
                           check=True, capture_output=True, text=True)
            dump = subprocess.run([OBJDUMP, "-d", "-M", "numeric,no-aliases", str(obj)],
                                  check=True, capture_output=True, text=True).stdout
        except subprocess.CalledProcessError as e:
            print(f"無法產生：{e.cmd[0]} 失敗（結束碼 {e.returncode}）：{e.stderr.strip()[:300]}", file=sys.stderr)
            return 2
    rows = []
    line_re = re.compile(r"^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S+)\s*(.*)$")
    for line in dump.splitlines():
        m = line_re.match(line)
        if not m:
            continue
        pc, word, mnem, ops = int(m.group(1), 16), int(m.group(2), 16), m.group(3), m.group(4)
        ops = re.sub(r"\s*#.*$", "", ops)  # 去掉 objdump 的註解（例如 x0 為基底時的「# 0 <.text>」）
        ops = re.sub(r"\s*<[^>]*>\s*$", "", ops)  # 去掉分支目標後面的 <符號名>
        try:
            fields = parse(pc, word, mnem, ops)
        except (ValueError, IndexError, AttributeError) as e:
            print(f"解析失敗：{line.strip()}：{e}", file=sys.stderr)
            return 1
        rows.append(f"{word:08x} {mnem} " + " ".join(f"{k}={v}" for k, v in fields.items()))
    out.parent.mkdir(parents=True, exist_ok=True)
    header = ("# test/vectors/decode.txt — 由 scripts/gen_decode_vectors.py 產生，不要手改。\n"
              f"# 標準答案來自 {AS} / {OBJDUMP} -M numeric,no-aliases（-march={MARCH}）。\n"
              "# 每行：指令字（十六進位） 助憶符 欄位=值 …；沒列出的欄位對那種格式沒有意義。\n")
    out.write_text(header + "\n".join(rows) + "\n", encoding="utf-8")
    mnems = sorted({r.split()[1] for r in rows})
    print(f"寫入 {out.relative_to(ROOT) if out.is_relative_to(ROOT) else out}：{len(rows)} 筆、{len(mnems)} 種指令")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
