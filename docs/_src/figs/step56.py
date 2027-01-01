"""第 56 章的圖（把除法與再量化切成好幾個週期）。時脈與面積讀 docs/_src/runs/step55（改之前）與 step56（改之後）裡 scripts/synth.py 印的那兩份。"""
import json
from pathlib import Path

from svgkit import Fig

RUNS = Path(__file__).resolve().parent.parent / "runs"
OLD, NEW = json.loads((RUNS / "step55/now.json").read_text()), json.loads((RUNS / "step56/after.json").read_text())
M, G, H, K = "var(--c-model)", "var(--c-npu)", "var(--c-host)", "var(--key)"
OK, BAD = "var(--ok)", "var(--bad)"
DIV, REQ, POOL, MAC = "平均池化的除法", "再量化", "池化，不含除法", "輸入：位址 → IBUF → 乘加"
T0, T1 = OLD["paths_ns"]["tt"], NEW["paths_ns"]["tt"]
S0, S1 = OLD["paths_ns"]["ss"], NEW["paths_ns"]["ss"]
# 規格 9.1 的表：改之前、改之後每一層的總週期
LAYERS = [("conv2d 3×3", 388, 391), ("max_pool", 201, 201), ("depthwise", 848, 872), ("relu", 101, 101), ("conv2d 1×1", 255, 261), ("avg_pool", 129, 193), ("fully_connected", 531, 537)]
C0, C1 = sum(a for _, a, _ in LAYERS), sum(b for _, _, b in LAYERS)
assert (C0, C1) == (2453, 2556)
US0, US1 = C0 * T0["全部"] / 1000, C1 * T1["全部"] / 1000


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:.1f}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def block(f, x, y, w, h, color, text, op=0.4, cls="lbl", dash=False):
    rect(f, x, y, w, h, color, op, dash)
    f.text(x + w / 2, y + h / 2 + 5, text, cls, "middle")


def mhz(ns):
    return f"{1000 / ns:.1f} MHz"


def cut():
    f = Fig(300, "一條長路中間放進正反器，變成好幾條短路；時脈的一格只要裝得下最長的那一段")
    f.text(20, 26, "改之前：一條長路，要在一個週期裡走完", "lbl")
    block(f, 20, 40, 34, 60, K, "", 0.5)
    block(f, 62, 40, 868, 60, BAD, "左移　→　乘　→　捨入　→　右移、加 zero point、夾值", 0.3)
    block(f, 938, 40, 34, 60, K, "", 0.5)
    f.arrow((62, 118), (930, 118))
    f.text(496, 138, "時脈的一格至少要這麼長", "bad", "middle")
    f.text(20, 176, "改之後：中間放三排正反器，每一段各走一個週期", "lbl")
    x = 20
    for t in ("左移", "乘", "捨入", "右移、加、夾"):
        block(f, x, 190, 34, 60, K, "", 0.5)
        block(f, x + 42, 190, 180, 60, G, t, 0.35)
        x += 230
    block(f, x, 190, 34, 60, K, "", 0.5)
    f.arrow((752, 268), (932, 268))
    f.text(842, 288, "只要裝得下最長的這一段", "ok", "middle")
    f.text(1020, 26, "■ 正反器", "key", "end")
    return f


def two_ways():
    f = Fig(372, "兩種切法。管線：四段電路各做各的，每個週期都收一個新的值。多週期：同一份電路重複用八次，做完才收下一個")
    f.text(20, 26, "管線（再量化）：像輸送帶", "lbl").text(20, 48, "四段電路都在，每個週期都放一個新的上去", "sm")
    f.text(540, 26, "多週期（除法）：像 for 迴圈", "lbl").text(540, 48, "電路只有一份，同一個值繞 8 圈", "sm")
    stages = ("左移", "乘", "捨入", "夾值")
    for t in range(6):
        y = 84 + 34 * t
        f.text(20, y + 20, f"週期 {t}", "sm")
        for s in range(4):
            p = t - s
            on = 0 <= p < 3
            block(f, 90 + 98 * s, y, 90, 28, G if on else M, f"第 {p} 個" if on else "", 0.45 if on else 0.08)
    for s, n in enumerate(stages):
        f.text(135 + 98 * s, 76, n, "sm", "middle")
    for t in range(8):
        y = 84 + 25 * t
        f.text(540, y + 16, f"週期 {t}", "sm")
        block(f, 620, y, 190, 20, BAD, f"第 0 個：商的位元 {7 - t}", 0.35)
    f.text(830, 180, "下一個值", "sm").text(830, 200, "等 8 圈做完才進得來", "sm")
    f.text(20, 318, "3 個值，第 3 個週期起每個週期出來一個", "ok").text(540, 318, "1 個值要 8 個週期，但只要一個減法器", "key")
    f.text(20, 352, "怎麼選：再量化每個輸出都要用，所以花面積買速度；平均池化的除法一張圖只有 8 次，所以慢慢算、省面積。", "sm")
    return f


def stages():
    f = Fig(268, "再量化的四段，段與段之間是正反器。每一段各做什麼，值在第幾個週期到")
    cols = (("第 1 段", "左移並夾值", "shifted", "32 位元"), ("第 2 段", "乘以 m", "product", "64 位元"), ("第 3 段", "捨入、取高 32 位", "high", "32 位元"), ("第 4 段", "右移、＋zp、夾值", "result", "8 位元"))
    f.text(20, 70, "累加值", "lbl").text(20, 90, "33 位元", "sm")
    f.arrow((84, 74), (108, 74))
    for i, (n, what, reg, w) in enumerate(cols):
        x = 112 + 226 * i
        block(f, x, 44, 150, 62, G, what, 0.35)
        f.text(x + 75, 34, n, "sm", "middle")
        if i < 3:
            f.arrow((x + 152, 74), (x + 168, 74))
            block(f, x + 170, 38, 20, 74, K, "", 0.7)
            f.text(x + 180, 134, reg, "mono", "middle").text(x + 180, 154, w, "sm", "middle")
            f.arrow((x + 192, 74), (x + 222, 74))
    f.text(1000, 134, "result", "mono", "end").text(1000, 154, "寫進 OBUF", "sm", "end")
    for i in range(4):
        f.text(112 + 226 * i + 75, 190, f"第 j ＋ {i} 個週期" if i else "第 j 個週期", "key", "middle")
    f.text(20, 226, "整段裡最貴的是 32 × 32 的乘法，所以它自己佔一個週期；捨入是一個 64 位元的加法，也自己一段。", "sm")
    f.text(20, 252, "m、s、zero point 不跟著走：同一批值做完之前它們不會變，少存好幾百個正反器。", "sm")
    return f


def timeline():
    f = Fig(292, "規格 4.3 的例子 A，週期 6 到 12：三個位置依序讀出來，各自晚三個週期寫出去；最後三個週期是等管線清空")
    x0, w = 220, 114
    for t in range(7):
        f.text(x0 + w * t + w / 2 - 4, 26, f"週期 {t + 6}", "sm", "middle")
    names = ("讀累加值（第 1 段）", "第 2 段", "第 3 段", "第 4 段，寫進 OBUF")
    for s, n in enumerate(names):
        y = 40 + 40 * s
        f.text(20, y + 21, n, "sm")
        for t in range(7):
            p = t - 1 - s
            on = 0 <= p < 3
            block(f, x0 + w * t, y, w - 8, 32, (OK if s == 3 else G) if on else M, f"位置 {p}" if on else "", 0.5 if on else 0.06)
    f.line((x0 + 4 * w - 4, 34), (x0 + 4 * w - 4, 206), dash=True)
    f.text(x0 + 2.5 * w, 226, "P = 3 個週期：每個週期送一個", "sm", "middle").text(x0 + 5.5 * w, 226, "多出來的 3 個週期", "key", "middle")
    f.text(20, 258, "P 個位置要 P ＋ 3 個週期，不是 4 × P。P 越大，多的 3 個週期越不明顯。", "lbl")
    f.text(20, 282, "週期 13 下一塊才開始載入權重。讓它和這 3 個週期重疊會更快，但控制變複雜，這一步不做。", "sm")
    return f


def travel():
    f = Fig(326, "值、有效、位址要走過一樣多排的正反器。少一排，寫進去的就是別人的值")
    x0, w = 210, 180
    for j, (title, skew, c) in enumerate((("對的：三樣東西都走 3 排", 0, OK), ("錯的：位址只走 2 排", 1, BAD))):
        y = 20 + 146 * j
        f.text(20, y + 10, title, "ok" if c == OK else "bad")
        f.text(20, y + 46, "從管線出來的值", "sm").text(20, y + 86, "同一個週期的位址", "sm")
        for t in range(4):
            a = t + skew
            block(f, x0 + w * t, y + 26, w - 12, 30, G, f"位置 {t} 的 int8", 0.45)
            block(f, x0 + w * t, y + 66, w - 12, 30, c if a < 4 else M, f"寫到位置 {a}" if a < 4 else "？", 0.35)
        f.text(940, y + 66, "每一格都對" if c == OK else "每一格都錯一位", "ok" if c == OK else "bad")
    f.text(20, 312, "值是對的、寫的次數也對，只有放錯地方。所以測試要比「哪個週期、寫到哪裡、寫什麼」，只比總數看不出來。", "key")
    return f


def longdiv():
    total, count = -350, 4
    n = abs(total) + count // 2
    f = Fig(454, "直式除法一步一步：350 加上半個除數是 352，除以 4，從商的最高位元開始，每個週期減減看，八個週期之後商是 0101 1000，就是 88")
    f.text(20, 26, f"4 格的總和是 −{abs(total)}，平均是多少？", "lbl")
    f.text(20, 50, f"先不管正負號：（350 ＋ 半個除數 2）÷ 4 ＝ 352 ÷ 4", "sm")
    heads = ((20, "週期"), (100, "剩下的"), (250, "減得了嗎？"), (560, "商的這一位"), (720, "到目前為止的商"))
    for x, t in heads:
        f.text(x, 84, t, "key")
    bits = ""
    rest = n
    for s in range(8):
        d = count << (7 - s)
        fits = rest >= d
        y = 94 + 36 * s
        rect(f, 14, y, 1006, 30, OK if fits else M, 0.25 if fits else 0.07)
        f.text(20, y + 20, str(s), "mono").text(100, y + 20, str(rest), "mono")
        f.text(250, y + 20, f"4 × {1 << (7 - s)} ＝ {d}，" + (f"夠，剩 {rest - d}" if fits else "不夠"), "lbl" if fits else "sm")
        bits += str(int(fits))
        rest -= d if fits else 0
        f.text(600, y + 20, str(int(fits)), "lbl").text(720, y + 20, bits + "·" * (7 - s), "mono")
    q = int(bits, 2)
    assert q == n // count == 88
    f.text(20, 412, f"商 ＝ {bits[:4]} {bits[4:]} ＝ {q}，再把負號放回去：−{q}（−87.5 往離 0 遠的方向進位）。", "lbl")
    f.text(20, 440, "為什麼 8 個就夠：int8 的平均最多 −128，絕對值 128 ＝ 1000 0000，剛好 8 個位元。", "sm")
    return f


def window():
    f = Fig(236, "2 乘 2 的平均池化，一個窗口的週期：改之前四格就寫出去，改之後再停八個週期做除法")
    w = 66
    f.text(20, 26, "改之前：4 個週期，最後一格又讀、又加、又除、又寫", "lbl")
    for i in range(4):
        block(f, 20 + w * i, 38, w - 6, 40, BAD if i == 3 else G, f"格 {i}" + ("÷" if i == 3 else ""), 0.45)
    f.text(20 + w * 4 + 8, 64, "一格 70 ns", "bad")
    f.text(20, 116, "改之後：4 ＋ 8 個週期", "lbl")
    for i in range(12):
        block(f, 20 + w * i, 128, w - 6, 40, G if i < 4 else K, f"格 {i}" if i < 4 else f"位 {11 - i}", 0.45)
    f.text(20 + w * 12 + 8, 154, f"一格 {T1['全部']:.0f} ns", "ok")
    f.text(20 + w * 4, 190, "迴圈的計數器停住；總和與個數留在正反器裡不動", "sm").text(20 + w * 12 - 6, 210, "↑ 這個週期寫進 OBUF", "sm", "end")
    f.text(20, 230, f"{4 * T0['全部']:.0f} ns → {12 * T1['全部']:.0f} ns：週期變 3 倍，時間反而變短。", "ok")
    return f


def layers():
    f = Fig(70 + 38 * 7 + 34, "每一層的總週期，改之前與改之後：平均池化多最多，最大池化與 ReLU 沒有變")
    f.text(20, 26, "一張影像，每一層的總週期", "lbl").text(1020, 26, "多幾個", "sm", "end")
    for i, (n, a, b) in enumerate(LAYERS):
        y = 42 + 38 * i
        f.text(20, y + 20, n, "sm")
        rect(f, 170, y, a * 0.78, 28, G, 0.35)
        if b > a:
            rect(f, 170 + a * 0.78, y, (b - a) * 0.78, 28, K, 0.85)
        f.text(180 + b * 0.78, y + 20, f"{a} → {b}" if b > a else str(a), "mono")
        f.text(1020, y + 20, f"＋{b - a}" if b > a else "0", "key" if b > a else "sm", "end")
    f.text(20, 42 + 38 * 7 + 30, f"合計 {C0} → {C1}，多 {C1 - C0} 個週期（{(C1 - C0) / C0:.1%}）：再量化 13 塊 × 3 ＝ 39，除法 8 次 × 8 ＝ 64。", "key")
    return f


def result():
    f = Fig(286, "三件事：時脈快了四倍多，週期數多百分之四，所以一張影像的時間剩下不到四分之一")
    rows = (("週期的長度", f"{T0['全部']:.1f} ns（{mhz(T0['全部'])}）", f"{T1['全部']:.1f} ns（{mhz(T1['全部'])}）", T1["全部"] / T0["全部"]),
            ("週期數", f"{C0}", f"{C1}", C1 / C0), ("一張影像", f"{US0:.0f} µs", f"{US1:.1f} µs", US1 / US0))
    for i, (n, a, b, r) in enumerate(rows):
        y = 20 + 78 * i
        f.text(20, y + 20, n, "lbl")
        if i:
            f.text(20, y + 46, ("×", "＝")[i - 1], "key")
        rect(f, 150, y, 600, 26, BAD if i != 1 else G, 0.3)
        f.text(770, y + 19, a, "sm")
        rect(f, 150, y + 30, 600 * r, 26, OK if i != 1 else K, 0.5)
        f.text(max(160 + 600 * r, 770), y + 49, b, "ok" if i != 1 else "key")
    f.text(20, 276, f"典型條件（25 °C、1.8 V）。最慢的條件是 {mhz(S0['全部'])} → {mhz(S1['全部'])}，{C0 * S0['全部'] / 1000:.0f} → {C1 * S1['全部'] / 1000:.0f} µs，一樣是 4 倍多。", "sm")
    return f


def ladder():
    rows = [(DIV, "平均池化的除法"), (REQ, "再量化"), (POOL, "池化，不含除法"), (MAC, "位址 → IBUF → 乘加"), ("權重：位址 → WBUF → 暫存器", "位址 → WBUF → 權重暫存器"), ("累加", "乘加 → 累加")]
    f = Fig(66 + 46 * len(rows) + 52, "各段最長的路，改之前與改之後：除法從七十奈秒降到十奈秒，再量化從三十三降到十四，現在最長的是池化")
    f.text(20, 26, "每一種路，最長的那一條（典型條件）", "lbl").text(1020, 26, "淡：改之前　實：改之後", "sm", "end")
    top = max(T1[k] for k, _ in rows)
    for i, (k, n) in enumerate(rows):
        y = 42 + 46 * i
        f.text(20, y + 24, n, "sm")
        rect(f, 250, y, T0[k] / T0[DIV] * 600, 16, M, 0.2)
        rect(f, 250, y + 18, T1[k] / T0[DIV] * 600, 16, BAD if T1[k] == top else OK if i < 2 else G, 0.55)
        f.text(262 + T0[k] / T0[DIV] * 600, y + 13, f"{T0[k]:.1f}", "sm").text(262 + T1[k] / T0[DIV] * 600, y + 32, f"{T1[k]:.1f} ns" + ("　← 現在最長" if T1[k] == top else ""), "bad" if T1[k] == top else "mono")
    y = 42 + 46 * len(rows) + 24
    f.text(20, y, f"新的第一名是池化：算位址 → 讀 IBUF → 比最大值 → 夾值 → 寫 OBUF，全部在一個週期。單獨看是 {mhz(T1[POOL])}。", "key")
    f.text(20, y + 24, "後面幾名擠在一起（14 到 16 ns），再修一個好處就不大了：要一次修好幾條，時脈才會再明顯變快。", "sm")
    return f


def area():
    f = Fig(250, "運算邏輯的面積，改之前與改之後：除法小了很多，再量化多了正反器，整體變小")
    def own(d, *ks):
        return sum(d["modules"][k]["own_um2"] for k in ks if k in d["modules"])
    groups = (("再量化與夾值", ("requant", "sat_clamp"), G), ("乘加", ("pe",), M), ("除法", ("ppu_div", "avg_div"), BAD), ("池化的其他部分", ("ppu",), H))
    full = OLD["logic_um2"]
    f.text(20, 26, "運算邏輯的面積（mm²；青色是池化的其他部分）", "sm")
    for j, (d, n) in enumerate(((OLD, "改之前"), (NEW, "改之後"))):
        y = 44 + 84 * j
        f.text(20, y + 34, n, "lbl")
        x, seen = 100, 0
        for g, ks, c in groups:
            a = own(d, *ks)
            seen += a
            w = a / full * 760
            rect(f, x, y, w - 2, 54, c, 0.45)
            if w > 70:
                f.text(x + w / 2, y + 24, g if w > 110 else g[:2], "lbl", "middle").text(x + w / 2, y + 44, f"{a / 1e6:.3f}", "mono", "middle")
            x += w
        w = (d["logic_um2"] - seen) / full * 760
        rect(f, x, y, w, 54, M, 0.12)
        f.text(x + w / 2, y + 34, "其他", "lbl", "middle")
        f.text(1020, y + 34, f"{d['logic_um2'] / 1e6:.3f} mm²", "lbl", "end")
    a, b = own(OLD, "ppu_div"), own(NEW, "avg_div")
    f.text(20, 216, f"除法 {a:,} → {b:,} µm²（剩 {b / a:.0%}）：從「一長串減法器」變成「一個減法器用 8 次」。", "ok")
    f.text(20, 240, f"再量化多了三排正反器（8 個單元、每個 128 位元），量起來只多 {(own(NEW, 'requant', 'sat_clamp') - own(OLD, 'requant', 'sat_clamp')) / 1e6:.3f} mm²。", "sm")
    return f
