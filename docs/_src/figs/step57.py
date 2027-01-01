"""第 57 章的圖（三條一起切）。時脈與面積讀 docs/_src/runs/step55–57 裡 scripts/synth.py 印的數字；v1 到 v4 是試過的原型。"""
import json
from pathlib import Path

from svgkit import Fig

RUNS = Path(__file__).resolve().parent.parent / "runs"
S55, OLD, NEW, V1, V2, V3, V4 = (json.loads((RUNS / f).read_text()) for f in ("step55/now.json", "step56/after.json", "step57/after.json", "step57/v1.json", "step57/v2.json", "step57/v3.json", "step57/v4.json"))
M, G, H, K = "var(--c-model)", "var(--c-npu)", "var(--c-host)", "var(--key)"
OK, BAD = "var(--ok)", "var(--bad)"
POOL, READ, REQ = "池化，不含除法", "輸入：位址 → IBUF → 乘加", "再量化"
WB, DIV, ACC, PRD = "權重：位址 → WBUF → 暫存器", "平均池化的除法", "累加", "池化：位址 → IBUF → 暫存器"


def tt(d, k="全部"):
    return d["paths_ns"]["tt"][k]


# 規格 9.1 的表：Step 56 與現在每一層的總週期
LAYERS = [("conv2d 3×3", 391, 392), ("max_pool", 201, 202), ("depthwise", 872, 880), ("relu", 101, 102), ("conv2d 1×1", 261, 263), ("avg_pool", 193, 194), ("fully_connected", 537, 539)]
C0, C1 = sum(a for _, a, _ in LAYERS), sum(b for _, _, b in LAYERS)
assert (C0, C1) == (2556, 2572)


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:.1f}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def block(f, x, y, w, h, color, text, op=0.4, cls="lbl", dash=False):
    rect(f, x, y, w, h, color, op, dash)
    f.text(x + w / 2, y + h / 2 + 5, text, cls, "middle")


def ff(f, x, y, h=44):
    rect(f, x, y, 14, h, K, 0.75)


def why():
    a, b, c, d = (tt(OLD, k) for k in (POOL, READ, REQ, WB))
    f = Fig(284, "三條路擠在一起：只修第一名，時脈只從 64 變成 68；三條都修，才碰得到下一群")
    f.text(20, 26, "Step 56 之後，最長的幾條路", "lbl").text(1020, 26, "修到哪裡，時脈就到哪裡", "sm", "end")
    for i, (n, t, c_, note) in enumerate((("池化：讀、比較、寫", a, BAD, f"現在 {1000 / a:.0f} MHz"), ("讀輸入 → 乘加", b, BAD, f"只修第 1 條：{1000 / b:.0f} MHz"), ("再量化", c, BAD, f"修前 2 條：{1000 / c:.0f} MHz"),
                                          ("讀權重（不在這次範圍）", d, M, f"三條都修：最多 {1000 / d:.0f} MHz"))):
        y = 44 + 44 * i
        f.text(20, y + 21, n, "sm")
        rect(f, 230, y, t * 32, 30, c_, 0.45)
        f.text(240 + t * 32, y + 21, f"{t:.1f} ns", "mono").text(1020, y + 21, note, "key" if i == 3 else "sm", "end")
    f.text(20, 244, "前三名只差 2 ns。一次修一條，每次只快一點點；一起修，第四名才是天花板。", "key")
    f.text(20, 270, "所以動手之前就知道目標：三條都切到 11 ns 以下就停。切得更細，時脈不會再動，只是多花週期。", "sm")
    return f


def pool():
    f = Fig(306, "池化切成兩段：這個週期算位址、讀 IBUF，下一個週期才比較、夾值、寫 OBUF")
    f.text(20, 26, f"以前：全部在一個週期（{tt(OLD, POOL):.1f} ns）", "lbl")
    ff(f, 20, 40)
    for x, w, t, c in ((40, 250, "三個數相加，算位址", M), (294, 236, "讀 IBUF", H), (534, 186, "比最大值、夾值", G), (724, 110, "寫 OBUF", H)):
        block(f, x, 40, w, 44, c, t)
    ff(f, 838, 40)
    f.text(20, 128, "現在：中間多一排正反器，位址在前一個週期先算好", "lbl")
    ff(f, 20, 142)
    block(f, 40, 142, 110, 44, M, "＋ 第幾條")
    block(f, 154, 142, 236, 44, H, "讀 IBUF")
    ff(f, 394, 142)
    f.text(401, 206, "讀到的值，還有「它是第一格嗎、在圖裡嗎、要寫到哪裡」", "sm", "middle")
    block(f, 414, 142, 186, 44, G, "比最大值、夾值")
    block(f, 604, 142, 110, 44, H, "寫 OBUF")
    ff(f, 718, 142)
    f.text(210, 128 + 104, f"前半 {tt(NEW, PRD):.1f} ns", "ok", "middle").text(560, 128 + 104, f"後半 {tt(NEW, POOL):.1f} ns", "ok", "middle")
    f.text(20, 266, "每個週期還是讀一格，只是每一格晚一個週期算完：整塊多 1 個週期，不是每一格多 1 個。", "key")
    f.text(20, 292, "位址提早算好不用多花正反器：以前存「起點」和「位移」，現在存加好的那個數。", "sm")
    return f


def overlap():
    f = Fig(236, "最大池化，2 乘 2 的窗口：讀和算各佔一列，錯開一個週期，整塊只多最後一個週期")
    x0, w = 190, 82
    for t in range(10):
        f.text(x0 + w * t + w / 2 - 4, 26, f"週期 {t}", "sm", "middle")
    f.text(20, 60, "前半：讀第幾格", "sm").text(20, 102, "後半：比、寫", "sm")
    for t in range(9):
        on = t < 8
        block(f, x0 + w * t, 40, w - 8, 32, H if on else M, f"{'甲' if t < 4 else '乙'} {t % 4}" if on else "", 0.5 if on else 0.06)
        on = t > 0
        last = on and (t - 1) % 4 == 3
        block(f, x0 + w * t, 82, w - 8, 32, OK if last else G if on else M, (f"{'甲' if t <= 4 else '乙'} {(t - 1) % 4}" + (" 寫" if last else "")) if on else "", 0.55 if on else 0.06)
    f.line((x0 + 8 * w - 4, 34), (x0 + 8 * w - 4, 122), dash=True)
    f.text(x0 + 8.5 * w, 140, "多的 1 個", "key", "middle")
    f.text(20, 172, "甲、乙是兩個窗口。讀到乙的第 0 格時，甲還在比最後一格：兩段電路同時在忙，像輸送帶。", "lbl")
    f.text(20, 200, "平均池化也一樣：停下來除的 8 個週期不變，後半段整個晚一個週期，所以總共也只多 1 個。", "sm")
    f.text(20, 224, "訊號也要一起晚：「這是第一格」要是沒有晚，就會拿新窗口的開頭去清掉舊窗口的最大值。", "sm")
    return f


def skew():
    f = Fig(352, "陣列的八列裡，只有第 0 列的輸入讀出來就直接進乘加；其他列本來就先進延遲線")
    f.text(20, 26, "一個向量同時讀出來，第 r 列要晚 r 個週期進陣列（第 20 章的斜切）", "lbl")
    for r in range(4):
        y = 44 + 50 * r
        f.text(20, y + 24, f"第 {r} 列", "sm")
        block(f, 90, y, 200, 36, H, "位址 → IBUF → 減 zp")
        for i in range(r):
            ff(f, 310 + 40 * i, y, 36)
        end = 310 + 40 * r
        f.arrow((294, y + 18), (306, y + 18)) if r else None
        f.arrow((end - (18 if r else 16), y + 18), (496, y + 18))
        block(f, 500, y, 110, 36, G, "乘加")
        if r == 0:
            f.text(630, y + 24, f"← 中間沒有正反器：讀和乘加擠在一個週期（{tt(OLD, READ):.1f} ns）", "bad")
        elif r == 1:
            f.text(630, y + 24, "← 本來就有，這幾列沒有問題", "ok")
    f.text(20, 262, "⋮", "sm")
    f.text(20, 282, "每一列都多放一排也行，但是每一塊都要多等 1 個週期，小 CNN 多 36 個。", "sm")
    f.text(20, 308, "只有第 0 列有問題，就只改第 0 列：提早一個週期讀，先存進正反器，進乘加的時間一點都沒有變。", "key")
    f.text(20, 334, "代價是 9 個正反器，加上記住「上一個窗口在哪裡」的 45 個；週期數多 0 個。", "ok")
    return f


def lead():
    f = Fig(286, "載入權重的最後一個週期，第 0 列就先讀第 0 個向量；進陣列的時間和以前相同")
    x0, w = 220, 114
    names = [f"載入 {i}" for i in (6, 7)] + [f"流過 {i}" for i in range(4)] + ["排空"]
    for t, n in enumerate(names):
        block(f, x0 + w * t, 20, w - 8, 28, M, n, 0.2, "lbl")
    rows = (("第 0 列讀（以前）", [None, None, 0, 1, 2, 3, None], H), ("第 0 列讀（現在）", [None, 0, 1, 2, 3, None, None], K), ("第 0 列進乘加", [None, None, 0, 1, 2, 3, None], G), ("第 1 列讀（沒有變）", [None, None, 0, 1, 2, 3, None], H), ("第 1 列進乘加", [None, None, None, 0, 1, 2, 3], G))
    for i, (n, ps, c) in enumerate(rows):
        y = 60 + 36 * i
        f.text(20, y + 20, n, "key" if i == 1 else "sm")
        for t, p in enumerate(ps):
            block(f, x0 + w * t, y, w - 8, 28, c if p is not None else M, f"向量 {p}" if p is not None else "", (0.2 if i == 0 else 0.55) if p is not None else 0.05)
    f.text(20, 264, "載入的時候 IBUF 本來就閒著，所以提早讀不用排隊，一個週期都不多花。", "ok")
    return f


def requant():
    f = Fig(276, "再量化從四段變成五段：在右移並捨入之後再切一刀")
    f.text(20, 26, "以前：4 段，最後一段又移、又捨入、又加、又夾、又寫", "lbl")
    x = 20
    for t, w, c in (("左移", 130, G), ("乘", 170, G), ("捨入取高位", 170, G), ("右移並捨入 → ＋zp → 夾值 → 寫", 420, BAD)):
        block(f, x, 40, w, 44, c, t)
        ff(f, x + w + 4, 40)
        x += w + 22
    f.text(x - 232, 106, f"{tt(OLD, REQ):.1f} ns", "bad", "middle")
    f.text(20, 142, "現在：5 段", "lbl")
    x = 20
    for t, w, c in (("左移", 130, G), ("乘", 170, K), ("捨入取高位", 170, G), ("右移並捨入", 199, G), ("＋zp → 夾值 → 寫", 199, G)):
        block(f, x, 156, w, 44, c, t)
        ff(f, x + w + 4, 156)
        x += w + 22
    f.text(257, 222, f"現在最長的是乘法：{tt(NEW, REQ):.1f} ns", "key", "middle")
    f.text(20, 262, "每一塊輸出通道多 1 個週期，小 CNN 13 塊，多 13 個（0.5%）；換到 13.8 → 10.0 ns。", "ok")
    return f


def tried():
    rows = (("Step 56", tt(OLD), 2556, "起點", M), ("切池化 ＋ 讀輸入", tt(V1), 2559, "留著", OK), ("＋ 右移的遮罩先算好", tt(V2), 2559, "沒有變短，不要", BAD), ("＋ 捨入改成先加再移", tt(V4), 2559, "反而變長，不要", BAD), ("＋ 再量化多一段", tt(V3), C1, "留著", OK), ("＋ 池化的位址先算好", tt(NEW), C1, "採用", OK))
    f = Fig(66 + 42 * len(rows) + 56, "試過的切法，用一張影像的時間比：兩種不多花週期的改法都沒有用，多花 13 個週期的那一種才有用")
    f.text(20, 26, "一張影像的時間 ＝ 週期的長度 × 週期數", "lbl")
    for i, (n, ns, cyc, say, c) in enumerate(rows):
        y, us = 42 + 42 * i, ns * cyc / 1000
        f.text(20, y + 21, n, "sm")
        rect(f, 210, y, us * 11, 30, c, 0.45)
        f.text(220 + us * 11, y + 21, f"{us:.1f} µs", "lbl").text(770, y + 21, f"{ns:.2f} ns × {cyc}", "mono").text(1020, y + 21, say, "ok" if c == OK else "bad" if c == BAD else "sm", "end")
    y = 42 + 42 * len(rows) + 24
    f.text(20, y, "第 3、4 種看起來很聰明：不多花週期、少幾個運算。合成之後才知道沒有用，所以先做原型再決定。", "key")
    f.text(20, y + 26, "「先加再移」少了一個比較，卻讓兩個 32 位元的加法接在一起；加法的進位要從頭走到尾，這才是最花時間的。", "sm")
    return f


def history():
    rows = (("Step 55", tt(S55), 2453), ("Step 56", tt(OLD), 2556), ("Step 57", tt(NEW), C1))
    f = Fig(262, "三步下來：週期數從 2453 變成 2572，一張影像從 172 微秒變成 28 微秒")
    f.text(150, 26, "時脈", "sm").text(300, 26, "一張幾個週期", "sm").text(440, 26, "一張要多久", "sm")
    for i, (n, ns, cyc) in enumerate(rows):
        y, us = 40 + 52 * i, ns * cyc / 1000
        f.text(20, y + 24, n, "lbl").text(150, y + 24, f"{1000 / ns:.1f} MHz", "mono").text(300, y + 24, str(cyc), "mono")
        rect(f, 440, y, us * 2.9, 36, BAD if i == 0 else K if i == 1 else OK, 0.45)
        f.text(450 + us * 2.9, y + 24, f"{us:.1f} µs" if i else f"{us:.0f} µs", "lbl")
    ss = NEW["paths_ns"]["ss"]["全部"]
    f.text(20, 218, f"這一步：時脈快 {tt(OLD) / tt(NEW) - 1:.0%}，週期多 {(C1 - C0) / C0:.1%}，一張的時間少 {1 - tt(NEW) * C1 / tt(OLD) / C0:.0%}。運算邏輯 {OLD['logic_um2'] / 1e6:.3f} → {NEW['logic_um2'] / 1e6:.3f} mm²。", "ok")
    f.text(20, 246, f"最慢的條件（100 °C、1.6 V）：{1000 / OLD['paths_ns']['ss']['全部']:.1f} → {1000 / ss:.1f} MHz，{OLD['paths_ns']['ss']['全部'] * C0 / 1000:.0f} → {ss * C1 / 1000:.0f} µs。", "sm")
    return f


def ladder():
    rows = [(READ, "位址 → IBUF → 乘加"), (WB, "位址 → WBUF → 權重暫存器"), (DIV, "平均池化的除法"), (REQ, "再量化"), (ACC, "乘加 → 累加"), (PRD, "池化：前半（讀）"), (POOL, "池化：後半（比、寫）")]
    f = Fig(66 + 38 * len(rows) + 56, "現在各段最長的路：四條擠在 10 到 11 奈秒，沒有單獨的瓶頸")
    f.text(20, 26, "每一種路，最長的那一條（典型條件）", "lbl").text(1020, 26, "虛線：時脈的一格", "sm", "end")
    for i, (k, n) in enumerate(rows):
        y, t = 42 + 38 * i, tt(NEW, k)
        f.text(20, y + 19, n, "sm")
        rect(f, 250, y, t * 56, 26, BAD if t > 10 else G, 0.5)
        f.text(260 + t * 56 if t < 10 else 244 + t * 56, y + 19, f"{t:.1f} ns", "mono", "start" if t < 10 else "end")
    top = 250 + tt(NEW) * 56
    f.line((top, 36), (top, 42 + 38 * len(rows)), dash=True)
    y = 42 + 38 * len(rows) + 24
    f.text(20, y, "前四名差不到 1 ns，這叫「平衡」：只切其中一條，時脈幾乎不會動。", "key")
    f.text(20, y + 26, f"要再快，讀輸入、讀權重、除法、乘法四條要一起切，第五名是累加（{1000 / tt(NEW, ACC):.0f} MHz）。兩條在讀緩衝區，最後還是要改記憶體的讀法。", "sm")
    return f
