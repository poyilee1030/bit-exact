#!/usr/bin/env python3
"""scripts/gen_random_rv32.py — 產生一支受約束的隨機 RV32IM 組語程式（Step 27）。

用法：scripts/gen_random_rv32.py --seed S [--length N] [--weight 名字=數字 …] [-o 檔案]

同一個種子在任何機器上產生同一支程式：亂數用入庫的 splitmix64（scripts/golden/rng.py，決策 D26）。
程式不檢查答案，交給 Spike 逐指令比（scripts/run_random.sh）。

為什麼要「受約束」：隨機的 32 個位元多半不是合法指令，或一跳就跳出程式。這裡的約束：
  - 一定會結束：分支與跳躍只往前；往回跳只有一種，用保留的暫存器 gp 倒數、最多 6 圈的迴圈
  - 不亂寫記憶體：載入與儲存只碰 random_data 開始的 256 個位元組
  - 常常撞在一起：一支程式挑 5 個「熱門」暫存器，八成的運算元用它們，相鄰指令才會互相依賴
  - 特別的值特別多：0、±1、最大、最小、只有一個位元是 1…；平均分布的亂數幾乎碰不到除以 0
  - 例外也測：固定比例的 ecall、ebreak、非法指令、沒對齊與沒有對應裝置的存取與跳躍；trap 處理程式跳過那一條再繼續

Step 28 照覆蓋率補的約束：除法溢位要兩個值同時到，直接安排一對；位移的兩端（−2048、2047）；迴圈用四種分支收尾；
位址（與跳躍的目標）偶爾先存進記憶體再讀回來，或先經過乘法，讓「剛載入、剛乘完就拿去用」真的發生。

--weight 改一條指令（sra=0）或一整類（load=5、exception=0）的權重。類別見 CLASSES。
（權重管的是「挑中這一項」。準備動作用的 li、la、addi、lui、只讀 CSR 用的 csrr 與迴圈收尾的分支不受它控制。）
結束碼：0 = 寫好了、2 = 用法錯誤。
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "golden"))
from rng import SplitMix64  # noqa: E402

# 類別 → (每條指令的權重, 指令)。權重是相對的：alu 每條 10、分支每條 12……
CLASSES = {
    "alu": (10, ["add", "sub", "sll", "slt", "sltu", "xor", "srl", "sra", "or", "and"]),
    "alu-imm": (10, ["addi", "slti", "sltiu", "xori", "ori", "andi"]),
    "shift-imm": (10, ["slli", "srli", "srai"]),
    "upper": (8, ["lui", "auipc"]),
    "muldiv": (10, ["mul", "mulh", "mulhsu", "mulhu", "div", "divu", "rem", "remu"]),
    "load": (12, ["lb", "lh", "lw", "lbu", "lhu"]),
    "store": (12, ["sb", "sh", "sw"]),
    "branch": (12, ["beq", "bne", "blt", "bge", "bltu", "bgeu"]),
    "jump": (10, ["jal", "jalr"]),
    "loop": (12, ["loop"]),
    "csr": (4, ["csrrw", "csrrs", "csrrc", "csrrwi", "csrrsi", "csrrci"]),
    "fence": (4, ["fence", "fence.i"]),
    "special": (40, ["li"]),  # 把一個特別的值放進暫存器
    "exception": (5, ["ecall", "ebreak", "illegal", "misaligned-load", "misaligned-store", "misaligned-jump",
                      "fault-load", "fault-store", "fault-jump"]),
}
RESERVED = {2, 3, 4}  # sp、gp、tp：外框用（test/asm/random_env.S）
DATA_BYTES = 256
WIDTH = {"lb": 1, "lbu": 1, "sb": 1, "lh": 2, "lhu": 2, "sh": 2, "lw": 4, "sw": 4}
# 一定不合法的編碼：全 0、全 1、保留的 opcode、合法 opcode 配上沒有定義的 funct3／funct7。
ILLEGAL = [0x00000000, 0xFFFFFFFF, 0x0000007F, 0x00003063, 0x00003003, 0x00003023, 0x40001033, 0x02001013, 0x04000033]
NOWHERE = 0x40000000  # 本模型與 Spike 都沒有東西的位址
SPECIAL = [0, 1, 2, 3, 7, 0xFFFFFFFF, 0xFFFFFFFE, 0x7FFFFFFF, 0x7FFFFFFE, 0x80000000, 0x80000001, 0x7F, 0x80, 0xFF, 0x100,
           0x7FFF, 0x8000, 0xFFFF, 0x10000, 0xFFFF8000, 0xFFFFFF80, 0x55555555, 0xAAAAAAAA]


class UsageError(Exception):
    pass


def parse_weights(items):
    """['sra=0', 'load=5'] → {指令: 權重}。單一指令的設定蓋過類別的。"""
    weights = {name: w for w, names in CLASSES.values() for name in names}
    given = []
    for item in items:
        name, eq, value = item.partition("=")
        if not eq or not value.isdigit() or (name not in weights and name not in CLASSES):
            raise UsageError(f"--weight {item}：要是「指令或類別=0 以上的整數」；類別有 {'、'.join(CLASSES)}")
        given.append((name, int(value)))
    for name, w in given:
        if name in CLASSES:
            weights.update({n: w for n in CLASSES[name][1]})
    for name, w in given:
        if name in weights:
            weights[name] = w
    if not any(w for name, w in weights.items() if name != "loop"):
        raise UsageError("除了 loop，至少要有一種指令的權重不是 0")
    return weights


class Program:
    def __init__(self, seed, length, weights):
        self.r = SplitMix64(seed)
        self.length = length
        self.names = [n for n, w in weights.items() if w]
        self.cumulative = []
        total = 0
        for n in self.names:
            total += weights[n]
            self.cumulative.append(total)
        free = [x for x in range(1, 32) if x not in RESERVED]
        self.free = free
        rest = list(free)
        self.hot = [rest.pop(self.r.range(0, len(rest) - 1)) for _ in range(5)]
        self.out = []
        self.pending = []  # 往前跳的目標：[還要再過幾項, 標籤]
        self.labels = 0
        self.loop_left = 0  # 迴圈的身體還剩幾項；0 = 不在迴圈裡

    # ---- 挑東西 ----
    def pick(self, items):
        return items[self.r.range(0, len(items) - 1)]

    def reg(self):  # 目的暫存器：偶爾是 x0（寫進去要沒有作用）
        if self.r.range(0, 15) == 0:
            return 0
        return self.pick(self.hot) if self.r.range(0, 9) < 8 else self.pick(self.free)

    def src(self):  # 來源：另外偶爾讀保留的三個
        return self.pick([2, 3, 4]) if self.r.range(0, 31) == 0 else self.reg()

    def value(self):
        k = self.r.range(0, 9)
        if k < 5:
            return self.pick(SPECIAL)
        if k < 7:
            return 1 << self.r.range(0, 31)
        return self.r.next() & 0xFFFFFFFF

    def imm12(self):
        return self.pick([0, 1, -1, 2047, -2048]) if self.r.range(0, 2) == 0 else self.r.range(-2048, 2047)

    def label(self):
        self.labels += 1
        return f"L{self.labels}"

    def forward(self):
        """往前 1–6 項的標籤。"""
        name = self.label()
        self.pending.append([self.r.range(1, 6), name])
        return name

    def emit(self, s):
        self.out.append("    " + s)

    def flush(self):  # 還沒放的標籤全部放在這裡：迴圈的邊界不能有跳躍穿過去
        self.out += [f"{name}:" for _, name in self.pending]
        self.pending = []

    # ---- 一項：多半是一條指令，有些要先準備位址 ----
    def item(self, name):
        x = lambda n: f"x{n}"  # noqa: E731
        rd, rs1, rs2 = self.reg(), self.src(), self.src()
        cls = next(c for c, (_, names) in CLASSES.items() if name in names)
        if name in ("div", "rem") and self.r.range(0, 7) == 0:
            # 溢位要「最小的負數 ÷ −1」兩個值同時在兩個來源裡：靠運氣，1866 次一次都沒有（Step 27 量的）
            rs1, rs2 = self.two()
            self.emit(f"li {x(rs1)}, 0x80000000")
            self.emit(f"li {x(rs2)}, -1")
        if cls in ("alu", "muldiv"):
            self.emit(f"{name} {x(rd)}, {x(rs1)}, {x(rs2)}")
        elif cls == "alu-imm":
            self.emit(f"{name} {x(rd)}, {x(rs1)}, {self.imm12()}")
        elif cls == "shift-imm":
            amount = self.pick([0, 1, 31]) if self.r.range(0, 2) == 0 else self.r.range(0, 31)
            self.emit(f"{name} {x(rd)}, {x(rs1)}, {amount}")
        elif cls == "upper":
            self.emit(f"{name} {x(rd)}, {self.pick([0, 1, 0xFFFFF, 0x80000, 0x7FFFF, self.r.range(0, 0xFFFFF)]):#x}")
        elif cls in ("load", "store"):
            self.memory(name, rd, rs2, self.r.range(0, DATA_BYTES // WIDTH[name] - 1) * WIDTH[name])
        elif cls == "branch":
            self.emit(f"{name} {x(rs1)}, {x(rs2)}, {self.forward()}")
        elif name == "jal":
            self.emit(f"jal {x(rd)}, {self.forward()}")
        elif name == "jalr":
            base, offset = self.pick(self.free), self.offset()
            # 位址先扣掉位移，再由 jalr 加回來；目標的最低位元要由硬體清掉，所以偶爾多加 1。
            odd = self.r.range(0, 1) if offset < 2047 else 0
            self.emit(f"la x{base}, {self.forward()} - ({offset})")
            self.detour(base)
            self.emit(f"jalr {x(rd)}, {offset + odd}(x{base})")
        elif name == "loop":
            if self.loop_left:
                return self.item(self.other())  # 迴圈不套迴圈：計數的暫存器只有一個
            self.flush()
            # 收尾的分支有四種寫法，都在 gp 數完時不跳；bge 要數到 −1 才停，所以少給一圈。
            self.loop_branch = self.pick(["bne gp, x0", "blt x0, gp", "bltu x0, gp", "bge gp, x0"])
            self.emit(f"li gp, {self.r.range(1, 6) - (self.loop_branch[:3] == 'bge')}")
            self.loop_label = self.label()
            self.out.append(f"{self.loop_label}:")
            self.loop_left = self.r.range(2, 10)
        elif cls == "csr":
            # 寫了也不影響程式怎麼走的那幾個。一半用 mscratch；mepc、mcause、mtval 先看一眼上一次例外留下的值再改掉
            # （下一次例外會重新寫好）。mcycle 讀到的值和「之前跑了幾條」有關，兩邊本來就不同：讀完立刻蓋掉，不讓它流出去。
            # mstatus、mie、mtvec 只讀：亂寫會讓中斷進來、或讓例外跳到不知道哪裡。
            csr = self.pick(["mscratch"] * 5 + ["mcause", "mepc", "mtval", "mcycle", "mcycleh",
                                                "mstatus", "mie", "mtvec"])
            if csr in ("mstatus", "mie", "mtvec") or csr in ("mcause", "mepc", "mtval") and self.r.range(0, 1):
                self.emit(f"csrr {x(rd)}, {csr}")
            elif csr.startswith("mcycle"):
                self.emit(f"{name} {x(rd)}, {csr}, {rs1 if name.endswith('i') else x(rs1)}")
                self.emit(f"li {x(rd)}, {self.value():#x}")
            elif name.endswith("i"):
                self.emit(f"{name} {x(rd)}, {csr}, {self.r.range(0, 31)}")
            else:
                self.emit(f"{name} {x(rd)}, {csr}, {x(rs1)}")
        elif cls == "fence":
            self.emit(name)
        elif name == "li":
            self.emit(f"li {x(rd)}, {self.value():#x}")
        elif name == "illegal":
            self.emit(f".word {self.pick(ILLEGAL):#010x}")
        elif name in ("misaligned-load", "misaligned-store"):
            op = self.pick(["lh", "lhu", "lw"] if name.endswith("load") else ["sh", "sw"])
            w = WIDTH[op]
            self.memory(op, rd, rs2, self.r.range(0, DATA_BYTES // w - 2) * w + self.r.range(1, w - 1))
        elif name == "misaligned-jump":
            base = self.pick(self.free)
            self.emit(f"la x{base}, random_trap + 2")  # 目標沒對齊 4：在這條 jalr 本身出例外，不會真的跳
            self.emit(f"jalr {x(rd)}, 0(x{base})")
        elif name in ("fault-load", "fault-store"):
            op = self.pick(["lb", "lh", "lw", "lbu", "lhu"] if name == "fault-load" else ["sb", "sh", "sw"])
            base = self.pick(self.free)
            self.emit(f"lui x{base}, {NOWHERE >> 12:#x}")
            self.emit(f"{op} x{rd if name == 'fault-load' else rs2}, {self.r.range(0, 511) * 4}(x{base})")
        elif name == "fault-jump":
            # 取指令就失敗：mepc 是目標本身，加 4 也回不來。先把回來的位址放在處理程式知道的地方。
            base, back = self.pick(self.free), self.label()
            self.emit(f"la x{base}, {back}")
            self.emit(f"sw x{base}, {DATA_BYTES + 8}(sp)")
            self.emit(f"lui x{base}, {NOWHERE >> 12:#x}")
            self.emit(f"jalr x{rd}, 0(x{base})")
            self.out.append(f"{back}:")
        else:
            self.emit(name)  # ecall、ebreak

    def memory(self, name, rd, rs2, at):
        """三分之一直接用 sp，其他先算一個位址放進暫存器：載入、儲存的位址就和前一條相依。"""
        data = rd if name[0] == "l" else rs2
        if self.r.range(0, 2) == 0:
            return self.emit(f"{name} x{data}, {at}(sp)")
        base, offset = self.pick(self.free), self.offset()
        if -2048 <= at - offset <= 2047:
            self.emit(f"addi x{base}, sp, {at - offset}")
        else:
            self.emit(f"la x{base}, random_data + {at - offset}")
        self.detour(base)
        self.emit(f"{name} x{data}, {offset}(x{base})")

    def offset(self):  # 位移：四分之一是兩端的值
        return self.pick([-2048, 2047]) if self.r.range(0, 3) == 0 else self.r.range(-2048, 2047)

    def detour(self, base):
        """算好的位址偶爾繞一下再用：存進記憶體再讀回來，乘以 1，或隔一兩條再用。
        值不變，但用它的那條指令等的對象與距離不同（Phase 8 的 hazard）。"""
        k = self.r.range(0, 7)
        if k == 0 and {"lw", "sw"} <= set(self.names):
            at = self.r.range(0, DATA_BYTES // 4 - 1) * 4
            self.emit(f"sw x{base}, {at}(sp)")
            self.emit(f"lw x{base}, {at}(sp)")
        elif k == 1 and "mul" in self.names:
            one = self.pick([x for x in self.free if x != base])
            self.emit(f"li x{one}, 1")
            self.emit(f"mul x{base}, x{base}, x{one}")
        elif k == 2:  # 中間隔一兩條不相干的：相依的距離變成 2、3
            for _ in range(self.r.range(1, 2)):
                self.emit(f"li x{self.pick([x for x in self.free if x != base])}, {self.r.range(-2048, 2047)}")

    def two(self):
        """兩個不同的暫存器。"""
        a = self.pick(self.free)
        return a, self.pick([x for x in self.free if x != a])

    def other(self):
        """照權重挑一種，但不要 loop（parse_weights 保證還有別的）。"""
        while (name := self.choose()) == "loop":
            pass
        return name

    def choose(self):
        k = self.r.range(1, self.cumulative[-1])
        return next(n for n, c in zip(self.names, self.cumulative) if k <= c)

    def text(self, header):
        for x in self.free:
            self.emit(f"li x{x}, {self.value():#x}")
        for _ in range(self.length):
            due = [p for p in self.pending if p[0] == 0]
            self.pending = [[n - 1, name] for n, name in self.pending if n > 0]
            self.out += [f"{name}:" for _, name in due]
            self.item(self.choose())
            if self.loop_left:
                self.loop_left -= 1
                if self.loop_left == 0:
                    self.close_loop()
        if self.loop_left:
            self.close_loop()
        self.flush()
        data = [f"    .word {self.value():#010x}" for _ in range(DATA_BYTES // 4)] + ["    .word 0, 0, 0  # trap 處理程式用：mcause、mtval、跳到沒有東西的位址之後要回哪裡"]
        return "\n".join([header, '#include "random_env.S"', "    RANDOM_BEGIN", *self.out, "    RANDOM_END", "    RANDOM_DATA", *data]) + "\n"

    def close_loop(self):
        self.loop_left = 0
        self.flush()
        self.emit("addi gp, gp, -1")
        self.emit(f"{self.loop_branch}, {self.loop_label}")


def generate(seed, length=300, weights=()):
    w = parse_weights(weights)
    extra = "".join(f" --weight {i}" for i in weights)
    return Program(seed, length, w).text(f"# scripts/gen_random_rv32.py --seed {seed} --length {length}{extra}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--seed", type=int, required=True)
    ap.add_argument("--length", type=int, default=300, help="幾項（多半一項一條指令）")
    ap.add_argument("--weight", action="append", default=[], metavar="名字=數字")
    ap.add_argument("-o", dest="out", default="-")
    a = ap.parse_args()
    try:
        if a.seed < 0 or a.length < 1:
            raise UsageError("--seed 要 ≥ 0、--length 要 ≥ 1")
        s = generate(a.seed, a.length, a.weight)
    except UsageError as e:
        print(f"gen_random_rv32：{e}", file=sys.stderr)
        return 2
    if a.out == "-":
        sys.stdout.write(s)
    else:
        Path(a.out).write_text(s, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
