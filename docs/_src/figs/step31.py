"""第 31 章的圖（CPU 的時序規格）。管線圖的數字直接讀 test/vectors/pipeline_cases.txt。"""
import sys
from pathlib import Path

from pipechart import chart
from svgkit import Fig

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "scripts"))
import pipeline_cases  # noqa: E402

CASES = {c.name: c for c in pipeline_cases.load()}


def rows(name, take=None):
    return [(r.asm.replace("0x800000", "0x…"), r.at) for r in CASES[name].rows[:take]]


def rect(f, x, y, w, h, color, op=0.6):
    f.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="3" fill="{color}" opacity="{op}"/>')


def stages():
    f = Fig(330, "五級管線。IF 抓指令、ID 解碼並讀暫存器、EX 運算、MEM 讀寫記憶體、WB 寫回暫存器。現在的模擬器一步做完這五件事，管線讓五條指令各做一件")
    for i, (s, what, c) in enumerate((("IF", ("用 PC 抓指令",), "--c-ref"), ("ID", ("解碼、讀暫存器",), "--c-host"), ("EX", ("運算、算位址、", "決定跳不跳"), "--c-model"),
                                      ("MEM", ("讀寫記憶體",), "--c-guest"), ("WB", ("寫回暫存器",), "--ok"))):
        f.box(20 + i * 206, 20, 176, 86, ("lbl", s), *(("sm", w) for w in what), center=True, stroke=c.strip("-"))
        if i < 4:
            f.arrow((196 + i * 206, 63), (224 + i * 206, 63))
    f.text(20, 142, "現在的模擬器：一步一條，做完五件事才換下一條", "lbl")
    for k in range(3):
        for j, c in enumerate(("--c-ref", "--c-host", "--c-model", "--c-guest", "--ok")):
            rect(f, 20 + (k * 5 + j) * 40, 156, 37, 24, f"var({c})", 0.5)
    f.text(640, 173, "3 條 = 15 格", "sm")
    f.text(20, 218, "管線：五條指令同時在不同的級", "lbl")
    for k in range(3):
        for j, c in enumerate(("--c-ref", "--c-host", "--c-model", "--c-guest", "--ok")):
            rect(f, 20 + (k + j) * 40, 232 + k * 28, 37, 24, f"var({c})", 0.5)
    f.text(320, 250, "3 條 = 7 格：第一條走 5 格，之後每格完成一條", "sm")
    f.text(320, 278, "N 條 = N + 4：這是理想。這一章規定什麼時候達不到。", "key")
    return f


def distance():
    f = Fig(400, "沒有 forwarding 的例子。add x2 要等 x1 寫回，停在 ID 兩個多週期；隔兩條的 add x6 等一個；隔三條的 add x9 不用等。總共 14 個週期")
    pos = chart(f, 20, 16, rows("distance_1_2_3"), cw=56)
    a, b = pos(5, 0), pos(5, 1)
    f.arrow((a[0] + 26, a[1] + 30), (b[0] + 26, b[1] - 1))
    c, d = pos(8, 1), pos(8, 3)
    f.arrow((c[0] + 26, c[1] + 30), (d[0] + 26, d[1] - 1))
    f.text(20, 310, "前半個週期 WB 寫，後半個週期 ID 讀：所以箭頭可以直直往下，同一個週期就讀到。", "sm")
    f.text(20, 336, "相隔 1 條：等 2 個；相隔 2 條：等 1 個；相隔 3 條：不用等。", "key")
    f.text(20, 362, "虛線的格子是停在原地。後面的 IF 也跟著停：前面沒走，它沒有地方去。", "sm")
    f.text(20, 388, "總週期 14 = 7 條 + 4 + 等值 3", "lbl")
    return f


def forwarding():
    f = Fig(360, "forwarding：EX 開始時，來源可以直接從 EX 和 MEM 之間、MEM 和 WB 之間的管線暫存器拿，不用等寫回。運算的結果下一條就能用；載入的值 MEM 結束才有，下一條要等一個週期")
    for i, s in enumerate(("ID", "EX", "MEM", "WB")):
        f.box(40 + i * 250, 60, 120, 70, ("lbl", s), center=True, stroke=("c-host", "c-model", "c-guest", "ok")[i])
        if i < 3:
            f.box(180 + i * 250, 70, 90, 50, ("sm", ("ID/EX", "EX/MEM", "MEM/WB")[i]), kind="tool", center=True)
            f.arrow((160 + i * 250, 95), (178 + i * 250, 95)).arrow((270 + i * 250, 95), (288 + i * 250, 95))
    f.arrow((475, 70), (475, 28), (340, 28), (340, 58)).text(408, 20, "上一條剛算好的", "key", "middle")
    f.arrow((725, 120), (725, 164), (360, 164), (360, 132)).text(545, 182, "再上一條的，或載入的值", "key", "middle")
    f.text(20, 222, "這兩條線要多一組選擇器；兩邊都有同一個暫存器時，拿比較新的（EX/MEM 那一條）。", "sm")
    f.grid(20, 240, [["2 個週期", "0"], ["2 個週期", "1 個週期"], ["2 個週期", "1 個週期"]], cw=200, ch=26, cols=["沒有 forwarding", "有 forwarding"],
           names=["算完接著用", "載入完接著用", "載入完接著存"], name_w=140, ok={(0, 1)}, hot={(1, 1), (2, 1)})
    f.text(600, 292, "載入的值要到 MEM 結束才有，", "sm").text(600, 312, "下一條在同一時刻就要用：", "sm").text(600, 332, "時間倒流不了，只能等 1 個。", "key")
    return f


def load_use():
    f = Fig(180, "載入後面接使用，有 forwarding。lw 在週期 4 的 MEM 讀到值，add 在 ID 多停一個週期，週期 5 進 EX。再下一條不用等")
    pos = chart(f, 20, 16, rows("load_use"), cw=56)
    a, b = pos(4, 0), pos(5, 1)
    f.arrow((a[0] + 46, a[1] + 30), (b[0] + 6, b[1] - 1))
    f.text(760, 60, "週期 4 結束才讀到，", "sm").text(760, 80, "週期 5 開始就用", "sm")
    f.text(20, 168, "總週期 8 = 3 條 + 4 + 等值 1", "lbl")
    return f


def flush():
    f = Fig(312, "跳躍的代價。beq 在週期 5 的 EX 才知道要跳，這時 ID、IF 已經放了後面兩條，作廢；週期 6 才從目標抓。沒跳的 bne 不用付代價")
    r = rows("branch")
    pos = chart(f, 20, 16, [r[0], r[1], r[2], ("（位址 + 4）", (4, 5, 0, 0, 0), "作廢"), ("（位址 + 8）", (5, 0, 0, 0, 0), "作廢"), r[3]], cw=56)
    a, b = pos(5, 2), pos(6, 5)
    f.arrow((a[0] + 40, a[1] + 30), (b[0] + 10, b[1] - 1))
    f.text(20, 274, "bne x0, x0 永遠不成立：照樣往下抓，沒有代價。beq x0, x0 永遠成立：週期 5 才知道，已經抓了 2 條。", "sm")
    f.text(20, 300, "總週期 10 = 4 條 + 4 + 作廢 2", "lbl")
    return f


def overlap():
    f = Fig(370, "兩個原因。上面同時發生：跳躍作廢的兩個週期裡，x1 已經寫回，相依不用再等，只多 2 個。下面前後發生：先等載入一個週期，再作廢兩條，多 3 個")
    f.text(20, 24, "同時發生：只算比較晚的那一個（沒有 forwarding）", "lbl")
    chart(f, 20, 34, rows("jump_hides_dependency"), cw=52)
    f.text(760, 86, "相隔 2 條本來要等 1 個，", "sm").text(760, 106, "作廢的 2 個週期蓋過它：多 2 個", "key")
    f.text(20, 196, "前後發生：相加（有 forwarding）", "lbl")
    chart(f, 20, 206, rows("load_branch"), cw=52)
    f.text(760, 258, "等到值，才知道要不要跳：", "sm").text(760, 278, "1 + 2，多 3 個", "key")
    f.text(20, 356, "規格寫成一個 max：四個「最早能進 EX 的週期」取最晚的。自然不會加兩次。", "sm")
    return f


def drain():
    f = Fig(200, "CSR 指令排空。csrrw 在 ID 等到 addi 寫回才進 EX，下一條等它寫回之後才開始抓。三條指令要 13 個週期")
    chart(f, 20, 16, rows("csr_drains"), cw=56, name_w=230)
    f.text(20, 162, "寫 mtvec、mstatus 會改變後面每一條的意思，所以先把前面做完、後面不要偷跑。例外、mret、fence.i 也一樣。", "sm")
    f.text(20, 188, "總週期 13 = 3 條 + 4 + 排空 6", "lbl")
    return f


def two_ways():
    f = Fig(280, "同一份規格，兩種算法。C++ 一個週期一個週期走管線暫存器；Python 用一條公式直接算每條進 EX 的週期。兩邊的每一格都要相同，才證明兩份都照規格")
    f.box(20, 90, 220, 90, ("lbl", "這一章的規格"), ("sm", "16 個手畫的例子"), ("sm", "每一格都是手算的"), kind="ref", center=True)
    f.box(340, 20, 320, 90, ("lbl", "公式（這一章）"), ("mono", "EX = max(空出來, 走得到,"), ("mono", "         拿得到, 排空完)"), kind="host", center=True)
    f.box(340, 160, 320, 90, ("lbl", "逐週期的模型（下一章，C++）"), ("sm", "五個管線暫存器，每個週期往前推"), kind="model", center=True)
    f.arrow((240, 120), (290, 120), (290, 65), (338, 65)).arrow((240, 150), (290, 150), (290, 205), (338, 205))
    f.box(760, 90, 260, 90, ("lbl", "每一格都相同"), ("sm", "做法不同、結果相同，"), ("sm", "才證明規格寫得夠清楚"), kind="ref", center=True)
    f.arrow((660, 65), (710, 65), (710, 120), (758, 120)).arrow((660, 205), (710, 205), (710, 150), (758, 150))
    return f
