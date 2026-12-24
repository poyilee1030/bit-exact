"""第 32 章的圖（管線模型與資料 hazard）。"""
from svgkit import Fig

CELLS = ("IF", "ID", "EX", "MEM", "WB")
C = {"lw": "var(--c-guest)", "add": "var(--c-model)", "addi": "var(--c-host)", "addi2": "var(--c-ref)"}


def rect(f, x, y, w, h, color, op=0.45, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def snapshot():
    f = Fig(330, "同一段程式，換一個方向看：一列是一個週期，五欄是五格。add 停在 ID 時，EX 收到空格，空格跟著往右走；lw 到 WB 的那個週期，add 讀到值，下一個週期進 EX")
    rows = [["add", "lw", None, None, None], ["addi", "add", "lw", None, None], ["addi", "add", "空", "lw", None],
            ["addi", "add", "空", "空", "lw"], ["addi2", "addi", "add", "空", "空"]]
    for i, s in enumerate(CELLS):
        f.text(150 + i * 130, 26, s, "lbl", "middle")
    f.text(20, 26, "週期", "sm")
    for k, r in enumerate(rows):
        y = 40 + k * 46
        f.text(36, y + 22, str(8 + k), "mono", "middle")
        for i, v in enumerate(r):
            x = 92 + i * 130
            if v == "空":
                f.raw(f'<rect x="{x}" y="{y}" width="116" height="34" rx="4" fill="none" stroke="var(--bad)" stroke-dasharray="4 3"/>')
                f.text(x + 58, y + 22, "空格", "bad", "middle")
            elif v:
                stay = k and rows[k - 1][i] == v
                rect(f, x, y, 116, 34, C[v], 0.15 if stay else 0.45, stay)
                f.text(x + 58, y + 22, v.replace("2", ""), "mono", "middle")
    f.text(770, 108, "週期 9：add 要 t0，", "sm").text(770, 128, "lw 還在 EX：停", "key")
    f.text(770, 164, "停的只有 ID 和 IF（虛線），", "sm").text(770, 184, "右邊照走", "sm")
    f.text(770, 216, "週期 11：lw 在 WB，", "sm").text(770, 236, "同一個週期就讀到", "ok")
    f.text(20, 296, "空格（bubble）= EX 這個週期沒有事做。模型就是在數「EX 收到幾個空格、為什麼」。", "key")
    f.text(20, 320, "這正是圖上兩個多出來的 ID：直的看一條指令，橫的看一個週期，是同一件事。", "sm")
    return f


def two_step():
    f = Fig(250, "兩段式更新。先只讀現在的五格，算出下一個週期的五格；全部算完才一起換上。和硬體的時脈邊緣一樣")
    for row, (name, y) in enumerate((("now_（這個週期）", 40), ("next（下個週期）", 150))):
        f.text(20, y + 24, name, "lbl")
        for i, s in enumerate(CELLS):
            f.box(200 + i * 120, y, 96, 42, ("mono", s), center=True, kind="model" if row == 0 else "ref")
    for i in range(4):
        f.arrow((262 + i * 120, 82), (356 + i * 120, 148))
    f.arrow((776, 171), (880, 171), (880, 20), (248, 20), (248, 38))
    f.text(892, 90, "全部算完，", "sm").text(892, 110, "才一起換上", "key")
    f.text(20, 226, "如果直接改 now_：先把 EX 搬到 MEM，再問「MEM 裡有沒有 lw」，問到的就是下一個週期的事。順序一換，答案就不同。", "sm")
    return f


def lookahead():
    f = Fig(230, "模型晚一條才抓。跳躍跳了沒有，要看下一條的位址才知道；所以收到下一條之後，前一條才放進 IF")
    f.box(20, 40, 230, 70, ("lbl", "模擬器"), ("sm", "一步做完一條"), kind="guest", center=True)
    f.box(330, 40, 230, 70, ("lbl", "held_"), ("sm", "先拿在手上的一條"), kind="tool", center=True)
    f.box(660, 40, 340, 70, ("lbl", "五格"), ("sm", "IF → ID → EX → MEM → WB"), kind="model", center=True)
    f.arrow((250, 75), (328, 75)).arrow((560, 75), (658, 75))
    f.text(289, 64, "push", "mono", "middle").text(609, 64, "fetch", "mono", "middle")
    f.text(20, 150, "手上：beq，在 80000020。新來的在 80000010，不是 80000024 → beq 跳了，後面兩條要作廢。", "key")
    f.text(20, 180, "跟著真的發生過的指令走，叫 trace-driven：模型不用自己算條件，也不可能走錯路，只要把作廢的時間補上。", "sm")
    f.text(20, 206, "代價：看不到作廢的那兩條是什麼指令。", "sm")
    return f


def find_trap():
    f = Fig(260, "Python 從逐指令紀錄找 trap。紀錄裡只有做完的指令；自己追暫存器，算出下一條應該在哪裡，和紀錄對不上的地方就是進了 trap")
    f.box(20, 40, 380, 150, ("lbl", "逐指令紀錄（只有做完的）"), ("mono", "80000000  addi x1, x0, 1"), ("mono", "80000100  csrr x1, mepc"), ("mono", "80000104  addi x1, x1, 4"), ("mono", "…"), kind="guest")
    f.box(480, 40, 220, 60, ("sm", "80000000 之後應該是"), ("mono", "80000004"), kind="host", center=True)
    f.box(480, 130, 220, 60, ("sm", "紀錄的下一條是"), ("mono", "80000100"), kind="guest", center=True)
    f.arrow((400, 84), (478, 70)).arrow((400, 104), (478, 156))
    f.box(780, 80, 240, 74, ("lbl", "對不上"), ("sm", "80000004 進了一次 trap，"), ("sm", "佔管線一格"), stroke="bad", center=True)
    f.arrow((700, 70), (778, 104)).arrow((700, 160), (778, 130))
    f.text(20, 222, "C++ 那邊直接問模擬器「這一步是不是 trap」。兩邊拿到指令的路不同，算法也不同，週期數還要相同。", "key")
    return f


def wrong_owner():
    f = Fig(270, "測試抓到的錯。csrrw 關上 IF，要等它自己寫回才打開；第一版只看 WB 裡是不是跳躍或排空的指令，結果更早的 beq 走到 WB 時就打開了")
    for i, s in enumerate(CELLS):
        f.text(258 + i * 130, 26, s, "lbl", "middle")
    for k, (name, cells) in enumerate((("beq 跳了，關上 IF", [None, None, "beq", None, None]),
                                       ("csrrw 進來，又關上", ["csrrw", None, None, "beq", None]),
                                       ("beq 走到 WB", [None, "csrrw", None, None, "beq"]))):
        y = 40 + k * 46
        f.text(20, y + 22, name, "sm")
        for i in range(5):
            f.raw(f'<rect x="{200 + i * 130}" y="{y}" width="116" height="34" rx="4" fill="none" stroke="var(--line)"/>')
        for i, v in enumerate(cells):
            if v:
                rect(f, 200 + i * 130, y, 116, 34, "var(--c-guest)" if v == "beq" else "var(--c-model)")
                f.text(258 + i * 130, y + 22, v, "mono", "middle")
    f.text(864, 146, "第一版：打開！", "bad").text(864, 166, "csrrw 還在 ID", "sm")
    f.text(20, 206, "正解：記得是誰關的。關的是跳躍，只看 EX 裡的跳躍；關的是排空，只看 WB 裡的排空。", "key")
    f.text(20, 234, "手畫的 8 個例子都沒有「跳躍之後緊接 CSR」，全部照過；抓到它的是另外寫的混合測試。", "sm")
    f.text(20, 258, "隨機程式也抓得到：100 支全部和公式不同；三支 C 程式卻都相同，因為它們沒有用到 CSR。", "sm")
    return f


def breakdown():
    f = Fig(250, "三支 C 程式的週期去了哪裡。真正在做事的只有一半左右，等值的最多，其次是跳躍作廢")
    data = [("crc32-O2", 88677, 74222, 23798, "2.105"), ("sort-O2", 138992, 57663, 39596, "1.700"), ("matmul-O2", 76439, 27592, 22024, "1.649")]
    parts = (("做事", "var(--ok)"), ("等值", "var(--bad)"), ("作廢", "var(--key)"))
    for i, (n, c) in enumerate(parts):
        rect(f, 140 + i * 110, 14, 18, 18, c)
        f.text(166 + i * 110, 28, n, "sm")
    for k, (name, ret, dat, ctl, cpi) in enumerate(data):
        y, x, total = 50 + k * 48, 140, ret + dat + ctl
        f.text(20, y + 22, name, "mono")
        for (n, c), v in zip(parts, (ret, dat, ctl)):
            w = 720 * v / total
            rect(f, x, y, w - 3, 34, c)
            f.text(x + w / 2, y + 22, f"{100 * v / total:.0f}%", "mono", "middle")
            x += w
        f.text(880, y + 22, f"CPI {cpi}", "lbl")
    f.text(20, 220, "CPI = 平均一條指令幾個週期。理想是 1；沒有 forwarding 時要 1.6 到 2.1。", "key")
    f.text(20, 244, "乘除法在這一章先當成 1 個週期，第 33 章補上，所以 matmul 的數字還會變。", "sm")
    return f
