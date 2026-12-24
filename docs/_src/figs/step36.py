"""第 36 章的圖（最小的工作切換）。"""
from svgkit import Fig

A, B, IRQ = "var(--c-model)", "var(--c-guest)", "var(--c-host)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def bars(f, x, y, items, h=40):
    for w, s, c, op in items:
        rect(f, x, y, w - 4, h, c, op)
        if s:
            f.text(x + w / 2 - 2, y + h / 2 + 5, s, "lbl", "middle")
        x += w
    return x


def switch():
    f = Fig(360, "換工作：A 的暫存器存到 A 的堆疊，sp 換成 B 的，再從 B 的堆疊還原，mret 回到 B 上次被打斷的地方")
    for x, name, color in ((20, "A", A), (780, "B", B)):
        f.text(x + 120, 24, f"工作 {name} 的堆疊", "lbl", "middle")
        rect(f, x, 36, 240, 74, color, 0.12)
        f.text(x + 120, 78, f"{name} 的區域變數", "sm", "middle")
        rect(f, x, 114, 240, 110, color, 0.4)
        f.text(x + 120, 150, "存檔：128 位元組", "lbl", "middle").text(x + 120, 176, "30 個暫存器", "sm", "middle").text(x + 120, 198, "mepc、mstatus", "sm", "middle")
    f.text(20, 250, "← A 的 sp 停在這裡", "sm").text(1020, 250, "B 的 sp 停在這裡 →", "sm", "end")
    f.box(400, 60, 240, 150, ("lbl", "CPU"), ("sm", "只有一組暫存器"), center=True)
    f.arrow((396, 150), (264, 150)).text(330, 138, "① 存", "key", "middle")
    f.text(520, 236, "② sp ← B 的 sp", "key", "middle")
    f.arrow((776, 150), (644, 150)).text(710, 138, "③ 還原", "key", "middle")
    f.text(520, 262, "④ mret：到 B 的 mepc", "key", "middle")
    f.text(20, 304, "沒在跑的工作，就只是記憶體裡的一份存檔。排程器只要記得每個人的 sp。", "lbl")
    f.text(20, 334, "B 完全感覺不到自己停過：每一個暫存器都和停下來的那一刻相同，連要做的下一條也是。", "sm")
    return f


def frame():
    f = Fig(330, "存檔裡有 32 個字。被打斷的工作存的是當時的值；從來沒跑過的工作，由 task_create 假造一份：mepc 填函式的位址，ra 填 task_exit")
    f.text(20, 24, "存檔的 32 個字（每格 4 位元組）", "lbl")
    rows = []
    for r in range(4):
        rows.append([("mepc" if i == 0 else "mstatus" if i == 2 else f"x{i}") for i in range(r * 8, r * 8 + 8)])
    f.grid(20, 36, rows, cw=80, ch=34, ok={(0, 0), (0, 1), (0, 2), (0, 3)})
    f.text(720, 60, "x0 永遠是 0，不用存", "sm").text(720, 82, "x2 就是 sp，記在別處", "sm").text(720, 104, "兩個空位剛好放另外兩個", "sm")
    f.text(20, 222, "第一次：還沒跑過，就假造一份「被打斷的樣子」", "lbl")
    f.grid(150, 238, [["函式的位址", "task_exit", "0x1880", "gp", "0"]], cw=130, ch=34, cols=None, ok={(0, 0), (0, 1), (0, 2), (0, 3)})
    for i, s in enumerate(("mepc", "x1（ra）", "mstatus", "x3", "其他")):
        f.text(150 + i * 130 + 65, 292, s, "sm", "middle")
    f.text(20, 320, "還原之後，正好站在函式的第一條指令，中斷是開的。函式 return 就會走進 task_exit。", "key")
    return f


def sixteen():
    f = Fig(300, "普通的中斷只要存 16 個暫存器，因為 C 函式保證把 s0 到 s11 還原。換工作的時候，C 函式回來之前別的工作已經跑過了，s0 被改掉沒有人還原")
    f.text(20, 26, "普通的中斷（第 18 章）：回到同一個人", "lbl")
    x = bars(f, 20, 38, ((200, "A：s0 = 7", A, 0.4), (360, "C 函式：用了 s0，離開前還原", IRQ, 0.3), (300, "A：s0 還是 7", A, 0.4)))
    f.text(x + 6, 63, "存 16 個就夠", "ok")
    f.text(20, 126, "換工作：中間隔了一個完全不相干的人", "lbl")
    x = bars(f, 20, 138, ((200, "A：s0 = 7", A, 0.4), (90, "換", IRQ, 0.3), (270, "B：s0 = 99", B, 0.45), (90, "換", IRQ, 0.3), (210, "A：s0 = 99", "var(--bad)", 0.45)))
    f.text(x + 6, 163, "只存 16 個", "bad")
    f.text(20, 218, "s0–s11 的約定是「呼叫的人和被呼叫的人」之間的。A 沒有呼叫 B，B 不欠它任何東西。", "key")
    f.text(20, 250, "所以全部都要存：30 個暫存器，加上 mepc 和 mstatus。", "sm")
    return f


def lost():
    f = Fig(330, "共用計數器的真實紀錄：A 讀到 32 被換出去，B 一路加到 40，A 回來把 33 寫回去，B 的 8 次都不見了")
    f.text(20, 26, "shared++ 是三條指令：讀、加、寫", "lbl")
    x0 = 90
    f.text(20, 72, "A", "lbl").text(20, 142, "B", "lbl")
    rect(f, x0, 46, 156, 40, A)
    f.text(x0 + 78, 71, "讀：32", "lbl", "middle")
    rect(f, x0 + 160, 46, 496, 40, A, 0.08, True)
    f.text(x0 + 408, 71, "停在這裡，手上拿著 32", "sm", "middle")
    rect(f, x0 + 660, 46, 200, 40, "var(--bad)", 0.45)
    f.text(x0 + 760, 71, "加 1，寫回 33", "lbl", "middle")
    rect(f, x0 + 160, 116, 496, 40, B)
    f.text(x0 + 408, 141, "讀、加、寫、讀、加、寫……寫到 40", "lbl", "middle")
    f.text(20, 206, "記憶體", "lbl")
    for x, s, c in ((x0, "32", "var(--line)"), (x0 + 580, "40", "var(--ok)"), (x0 + 784, "33", "var(--bad)")):
        rect(f, x, 180, 76, 40, c, 0.3)
        f.text(x + 38, 206, s, "lbl", "middle")
    f.arrow((x0 + 80, 200), (x0 + 576, 200)).arrow((x0 + 660, 200), (x0 + 780, 200))
    f.text(20, 262, "A 寫回去的時候，不知道自己手上的 32 已經過期。", "key")
    f.text(20, 294, "關中斷，就是保證「讀、加、寫」做完之前不會換人。只包這三條：關著的時候，誰都插不進來。", "sm")
    return f
