"""第 33 章的圖（forwarding、load-use、多週期運算）。"""
from pipechart import chart
from svgkit import Fig


def rect(f, x, y, w, h, color, op=0.45, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def before_after():
    f = Fig(330, "三支 C 程式關掉與打開 forwarding。等值的週期從兩到四成變成幾乎沒有，剩下的是跳躍作廢與乘除法")
    data = [("crc32-O2", (88677, 74222, 23798, 8192), (88677, 4302, 23798, 8192), ("2.198", "1.409")),
            ("sort-O2", (138992, 57663, 39596, 5630), (138992, 204, 39596, 5630), ("1.740", "1.327")),
            ("matmul-O2", (76439, 27592, 22024, 17870), (76439, 142, 22024, 17870), ("1.883", "1.524"))]
    parts = (("做事", "var(--ok)"), ("等值", "var(--bad)"), ("作廢", "var(--key)"), ("乘除法", "var(--c-host)"))
    for i, (n, c) in enumerate(parts):
        rect(f, 230 + i * 100, 12, 18, 18, c)
        f.text(256 + i * 100, 26, n, "sm")
    y = 46
    for name, off, on, cpi in data:
        f.text(20, y + 36, name, "mono")
        unit = 640 / sum(off)
        for k, (row, label) in enumerate(((off, "關"), (on, "開"))):
            x = 230
            f.text(150, y + 19 + k * 32, f"forwarding {label}", "sm", "middle")
            for (n, c), v in zip(parts, row):
                w = v * unit
                if w > 3:
                    rect(f, x, y + k * 32, w - 2, 26, c)
                x += w
            f.text(886, y + 19 + k * 32, f"CPI {cpi[k]}", "key" if k else "sm")
        y += 82
    f.text(20, 316, "每一對用同一把尺：條子短了，就是少跑的週期。三支都少了兩到三成半。", "key")
    return f


def loop():
    f = Fig(300, "第 32 章的迴圈打開 forwarding。add 只等 lw 一個週期，bne 不用等 addi；一圈從 11 個週期變成 8 個")
    rows = [("lw   t0, 0(a1)", (5, 6, 7, 8, 9)), ("add  a0, a0, t0", (6, 7, 9, 10, 11)), ("addi a1, a1, 4", (7, 9, 10, 11, 12)),
            ("addi a2, a2, -1", (9, 10, 11, 12, 13)), ("bne  a2, x0, loop", (10, 11, 12, 13, 14)), ("lw   t0, 0(a1)", (13, 14, 15, 16, 17))]
    shifted = [(n, tuple(c - 4 for c in at)) for n, at in rows]
    pos = chart(f, 20, 16, shifted, cw=56)
    a, b = pos(4, 0), pos(5, 1)
    f.arrow((a[0] + 46, a[1] + 30), (b[0] + 6, b[1] - 1))
    a, b = pos(7, 3), pos(8, 4)
    f.arrow((a[0] + 46, a[1] + 30), (b[0] + 6, b[1] - 1))
    f.text(20, 272, "上面的箭頭從 MEM 出來：要等 1 個（load-use）。下面的從 EX 出來：不用等。", "key")
    f.text(20, 294, "週期從這一圈的 lw 開始數。一圈：沒有 forwarding 11 個週期，有 8 個。", "sm")
    return f


def which():
    f = Fig(250, "有 forwarding 時停不停，只剩一個問題：要的值是不是載入，而且載入還在 EX")
    f.box(20, 90, 220, 70, ("lbl", "ID 裡的我"), ("sm", "要讀 x1"), kind="guest", center=True)
    f.box(320, 20, 330, 64, ("lbl", "EX 裡有人要寫 x1"), ("sm", "是載入：下一個週期才讀記憶體"), stroke="bad", center=True)
    f.box(320, 96, 330, 64, ("lbl", "EX 裡有人要寫 x1"), ("sm", "是運算：這個週期結束就有"), kind="ref", center=True)
    f.box(320, 172, 330, 64, ("lbl", "MEM 裡有人要寫 x1"), ("sm", "不管是什麼，這個週期結束都有"), kind="ref", center=True)
    f.text(690, 56, "停 1 個週期", "bad").text(690, 132, "不停：從 EX/MEM 拿", "ok").text(690, 208, "不停：從 MEM/WB 拿", "ok")
    for y in (52, 128, 204):
        f.arrow((240, 125), (280, 125), (280, y), (318, y))
    return f


def divide():
    f = Fig(250, "除法佔住 EX。後面的 addi 和它不相干也過不去，因為 EX 只有一格。這裡畫 5 個週期，預設是 34")
    pos = chart(f, 20, 16, [("div  x1, x2, x3", (1, 2, 3, 8, 9)), ("addi x4, x0, 1", (2, 3, 8, 9, 10)), ("addi x5, x0, 1", (3, 8, 9, 10, 11))], cw=56)
    assert pos
    f.text(20, 160, "forwarding 幫不上忙：不是值沒到，是位子被佔住。停頓記在「多週期」，不記在「等值」。", "key")
    f.text(20, 190, "sort 只有 110 次除法（印十進位數字用的），多花 3630 個週期；1000 次乘法才多花 2000 個。", "sm")
    return f


def newest():
    f = Fig(210, "兩條都寫 x1。後寫的才是對的值：先載入再運算，不用等；先運算再載入，要等一個週期")
    for k, (rows, note, cls) in enumerate(((["lw   x1, 0(x3)", "addi x1, x0, 1", "add  x2, x1, x1"], "拿 addi 的：不用等", "ok"),
                                           (["addi x1, x0, 1", "lw   x1, 0(x3)", "add  x2, x1, x1"], "拿 lw 的：等 1 個", "bad"))):
        x = 20 + k * 510
        f.box(x, 20, 230, 110, *(("mono", r) for r in rows), kind="guest")
        f.text(x + 250, 82, note, cls)
    f.text(20, 166, "檢查的順序就是答案：先看 EX（比較新），再看 MEM。寫反了，兩條寫同一個暫存器時就會拿到舊的值。", "key")
    f.text(20, 194, "時序模型不搬值，寫反只會算錯週期；真的硬體寫反，程式的結果就錯了。", "sm")
    return f
