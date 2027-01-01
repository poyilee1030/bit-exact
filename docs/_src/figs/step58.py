"""第 58 章的圖（緩衝區換成 SRAM）。時脈與面積讀 docs/_src/runs/ 裡 scripts/synth.py 印的數字。"""
import json
from pathlib import Path

from svgkit import Fig

RUNS = Path(__file__).resolve().parent.parent / "runs"
OLD, NEW = (json.loads((RUNS / f).read_text()) for f in ("step57/after.json", "step58/after.json"))
M, G, H, K = "var(--c-model)", "var(--c-npu)", "var(--c-host)", "var(--key)"
OK, BAD = "var(--ok)", "var(--bad)"
C0, C1 = 2572, 2609  # 小 CNN 一張（規格 9.1）
MEM0 = sum(OLD["memories_um2"].values()) / 1e6
MEM1 = sum(s["area_um2"] for s in NEW["srams"].values()) / 1e6
AREA = {k: s["area_um2"] / 1e6 for k, s in NEW["srams"].items()}


def tt(d, k="全部"):
    return d["paths_ns"]["tt"][k]


T0, T1 = tt(OLD), tt(NEW)
US0, US1 = T0 * C0 / 1000, T1 * C1 / 1000
HALF = [k for k in NEW["paths_ns"]["tt"] if "出值" in k]
REST = max(tt(NEW, k) for k in HALF) / 2 - NEW["access_ns"]["tt"]  # SRAM 出值之後，到正反器還要多久
OTHER = max(v for k, v in NEW["paths_ns"]["tt"].items() if k != "全部" and k not in HALF)


def clock_ns(access):
    """SRAM 在下降緣之後 access ns 出值時，時脈最短幾 ns。"""
    return max(OTHER, 2 * (access + REST))


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:.1f}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def block(f, x, y, w, h, color, text, op=0.4, cls="lbl", dash=False):
    rect(f, x, y, w, h, color, op, dash)
    f.text(x + w / 2, y + h / 2 + 5, text, cls, "middle")


def ports():
    one = NEW["srams"]["u_wbuf"]["area_um2"] / 4 / 1e6
    f = Fig(318, "同一行 mem[addr]，寫 C++ 是一次讀取，做成電路是一組 8192 選 1 的選擇器；SRAM 一塊只有兩個埠")
    f.text(20, 26, "以前：mem[addr] 讀 8 次", "lbl").text(540, 26, "SRAM：一塊兩個埠", "lbl")
    block(f, 20, 42, 120, 190, H, "65536", 0.35)
    f.text(80, 156, "個正反器", "sm", "middle")
    for i in range(8):
        y = 42 + 24 * i
        f.line((140, 137), (186, y + 11), dash=True)
        block(f, 188, y, 150, 20, BAD, "8192 選 1", 0.35, "sm")
        f.text(350, y + 15, f"第 {i} 個位元組", "sm")
    block(f, 540, 42, 210, 130, H, "512 列 × 4 位元組", 0.35)
    f.text(645, 126, f"{one:.2f} mm²", "sm", "middle")
    for i, (t, y) in enumerate((("埠 0：讀一列，或寫一列", 62), ("埠 1：讀一列", 122))):
        f.arrow((754, y + 14), (800, y + 14))
        block(f, 804, y, 216, 28, OK, t, 0.3, "sm")
    f.text(540, 204, "一個週期最多給兩個位址。", "key").text(540, 230, "想讀第三個地方？排隊，或多放一塊。", "sm")
    f.text(20, 264, f"8 KiB、讀 8 個地方：{OLD['memories_um2']['u_ibuf'] / 1e6:.1f} mm²，大部分是選擇器，不是存資料的格子。", "bad")
    f.text(540, 264, f"8 KiB 是 4 塊：{4 * one:.1f} mm²。", "ok")
    f.text(20, 298, "C++ 的 vector 愛讀幾次就讀幾次；硬體的每一個「同時讀」都是真的電路，第 55 章量到它佔了全部面積的 98%。", "sm")
    return f


def wave():
    x0, w = 190, 250
    f = Fig(330, "SRAM 讀一次：上升緣收位址，下降緣之後才出值，下一個上升緣之前要存起來")
    for t, n in enumerate(("週期 0", "週期 1", "週期 2")):
        f.text(x0 + w * t + w / 2, 24, n, "sm", "middle")
    d = f"M {x0} 40"
    for t in range(3):
        d += f" H {x0 + w * t} V 40 H {x0 + w * t + w / 2} V 70 H {x0 + w * (t + 1)}" if t == 0 else f" V 40 H {x0 + w * t + w / 2} V 70 H {x0 + w * (t + 1)}"
    f.raw(f'<path d="{d}" fill="none" stroke="{K}" stroke-width="2"/>')
    f.text(20, 62, "時脈", "sm")
    for t in range(1, 3):
        f.line((x0 + w * t, 34), (x0 + w * t, 262), dash=True)
    f.text(20, 114, "給 SRAM 的位址", "sm")
    block(f, x0 + 90, 94, w - 94, 32, M, "第 7 列", 0.35)
    f.text(20, 164, "SRAM 出來的值", "sm")
    block(f, x0 + w + 4, 144, w / 2 + 62, 32, M, "還沒好", 0.08, "sm")
    block(f, x0 + w * 1.5 + 72, 144, w / 2 - 76, 32, H, "值", 0.6)
    f.text(20, 214, "正反器", "sm")
    block(f, x0 + w * 2 + 6, 194, w - 12, 32, G, "值，整個週期都能用", 0.5)
    f.arrow((x0 + w - 2, 126), (x0 + w - 2, 142))
    f.text(x0 + w - 10, 142, "① 上升緣收位址", "key", "end")
    f.text(x0 + w * 1.5 + 66, 192, "② 下降緣之後才出值", "key", "end")
    f.text(x0 + w * 2 + 12, 246, "③ 下一個上升緣存起來", "key")
    f.text(20, 284, "所以週期 0 給位址，週期 2 才用得到值。而且 ② 到 ③ 只剩不到半個週期，中間不能放什麼運算。", "lbl")
    f.text(20, 312, "沒有存起來，值在下一個上升緣就沒了：和「記憶體會記住」的直覺不一樣，記住的是裡面的格子，不是輸出腳。", "sm")
    return f


def copies():
    f = Fig(356, "輸入緩衝：同一份資料抄四份，陣列的八列各自有一個專用的埠，永遠不用排隊")
    f.text(20, 26, "寫：DMA 一次 8 個位元組，四份都寫一樣的", "lbl").text(1020, 26, "讀：一列一個埠，八個位址互不相干", "lbl", "end")
    for k in range(4):
        y = 44 + 62 * k
        f.arrow((160, 168), (226, y + 24))
        rect(f, 230, y, 420, 50, H, 0.1)
        f.text(242, y + 31, f"第 {k} 份", "sm")
        for b in range(4):
            block(f, 312 + 82 * b, y + 8, 76, 34, H, f"塊 {b}", 0.45, "sm")
        for p in range(2):
            f.arrow((654, y + 13 + 24 * p), (716, y + 13 + 24 * p))
            f.text(726, y + 18 + 24 * p, f"埠 {p} → 陣列第 {2 * k + p} 列", "sm")
    block(f, 30, 144, 126, 48, M, "DMA", 0.3)
    f.text(20, 312, f"8 KiB 的資料用掉 32 KiB 的 SRAM：{AREA['u_ibuf']:.1f} mm²。拿面積換時間。", "key")
    f.text(20, 340, "為什麼八個位址不相干？第 r 列要的是窗口裡第 r 個點：3×3 的濾波器、8 個通道，八個點散在三列像素裡。", "sm")
    return f


def choice():
    wb, ac = AREA["u_wbuf"] + AREA["u_obuf"], AREA["u_acc"]
    one = AREA["u_ibuf"] / 4
    # 多等幾個週期：一個埠一個週期讀一段相鄰的位元組，第 (p, k) 的 8 個點分成幾段，就要幾個埠（小 CNN 逐層算出來的）。
    rows = ((1, C1 + 448, "2 個埠"), (2, C1 + 128, "4 個埠"), (4, C1, "8 個埠"))
    rows = tuple((n, c, p, one * n + wb + ac) for n, c, p in rows)
    f = Fig(300, "抄幾份？少抄省面積，但是讀不完就要多等；份數 1 和 2 是用公式估的，沒有真的做")
    for x, t in ((20, "輸入緩衝抄幾份"), (200, "全部 SRAM 的面積"), (560, f"一張影像（時脈都用 {1000 / T1:.0f} MHz 算）")):
        f.text(x, 26, t, "lbl")
    for i, (n, c, p, a) in enumerate(rows):
        y, us = 44 + 58 * i, c * T1 / 1000
        mine = n == 4
        f.text(20, y + 25, f"{n} 份，{p}", "key" if mine else "sm")
        rect(f, 200, y, a * 27, 38, H, 0.5 if mine else 0.25, not mine)
        f.text(208 + a * 27, y + 25, f"{a:.1f} mm²", "mono")
        rect(f, 560, y, us * 8.2, 38, G, 0.5 if mine else 0.25, not mine)
        f.text(568 + us * 8.2, y + 25, f"{us:.1f} µs（{'' if mine else '約 '}{c} 週期）", "mono")
    f.text(20, 244, "選 4 份：判斷的標準一直是一張影像的時間。只放 1 份可以再少 3.4 mm²，代價是慢約 17%。", "key")
    f.text(20, 272, "多等的幾乎都是 depthwise：它的 8 個點來自 8 個不同的像素，同一個通道的值在記憶體裡不相鄰，一次只撈得到一個。", "sm")
    return f


def line():
    f = Fig(322, "權重與輸出緩衝：四塊並排，一段相鄰的位元組從哪裡開始都能一個週期讀到")
    f.text(20, 26, "要位址 26 起的 8 個位元組（26 = 第 1 列、第 10 格）", "lbl")
    x0, w = 150, 52
    for b in range(4):
        f.text(x0 + w * (4 * b + 2) + 8 * b, 54, f"塊 {b}", "sm", "middle")
    for r in range(3):
        y = 64 + 44 * r
        f.text(20, y + 23, f"第 {r} 列", "sm")
        for q in range(16):
            a = 16 * r + q
            on = 26 <= a < 34
            block(f, x0 + w * q + 8 * (q // 4), y, w - 5, 34, OK if on else M, str(a), 0.55 if on else 0.08, "mono")
    f.text(20, 226, "塊 2、塊 3 看第 1 列，塊 0、塊 1 看第 2 列：每一塊還是只讀一列。", "key")
    f.text(20, 254, "規則：在起點前面的那幾塊看下一列。然後把 16 個位元組轉一圈，讓 26 排到最前面。", "lbl")
    f.text(20, 282, f"資料只有一份，一塊都沒有多：8 KiB 剛好 4 塊，{AREA['u_wbuf']:.1f} mm²。前提是要的東西相鄰。", "ok")
    f.text(20, 308, "寫的時候反過來轉，再告訴每一塊只改哪幾個位元組（wmask）。", "sm")
    return f


def column():
    f = Fig(372, "卷積的權重同一個輸出通道排在一起，所以一個週期載入陣列的一行，而不是一列")
    f.text(20, 26, "權重在檔案裡的順序（conv2d，K = 9，8 個輸出通道）", "lbl")
    for m in range(5):
        block(f, 20 + 200 * m, 40, 194, 32, (G, H, K, M, M)[m], f"通道 {m}：k0 k1 … k8" if m < 3 else ("通道 3 …" if m == 3 else "…"), 0.35 if m < 3 else 0.12, "sm")
    for side, (x, title, c) in enumerate(((20, "以前：週期 0 載入第 0 列", BAD), (560, "現在：週期 0 載入第 0 行", OK))):
        f.text(x, 110, title, "lbl")
        for r in range(4):
            for q in range(4):
                hit = r == 0 if side == 0 else q == 0
                block(f, x + 62 * q, 122 + 38 * r, 56, 32, (G, H, K, M)[q], f"k{r} m{q}", 0.75 if hit else 0.12, "mono")
        f.text(x, 300, "第 0 列是每個通道的 k0：隔 9 個才有一個" if side == 0 else "第 0 行是通道 0 的 k0 到 k7：八個相鄰", "bad" if side == 0 else "ok")
        f.text(x, 322, "要 8 個不相干的位址" if side == 0 else "一段就拿完", "sm")
    f.arrow((290, 196), (540, 196))
    f.text(415, 186, "轉 90 度", "key", "middle")
    f.text(20, 356, "都是 8 個週期載完 64 個，載完之後陣列裡的值一模一樣。depthwise 的權重剛好反過來排，所以它照舊一次一列。", "lbl")
    return f


def acc():
    f = Fig(290, "累加器要讀、加、寫回：結果照順序來，所以兩個週期之前就知道要先讀哪一列")
    x0, w = 210, 116
    for t in range(7):
        f.text(x0 + w * t + w / 2 - 4, 26, f"週期 {t}", "sm", "middle")
    rows = (("埠 1：給位址", 0, H), ("SRAM 出值、存起來", 1, M), ("加上新的、從埠 0 寫回", 2, G))
    for i, (n, lag, c) in enumerate(rows):
        y = 40 + 46 * i
        f.text(20, y + 22, n, "sm")
        for t in range(7):
            p = t - lag
            on = 0 <= p < 5
            block(f, x0 + w * t, y, w - 8, 34, c if on else M, f"第 {p} 列" if on else "", 0.5 if on else 0.05)
    rect(f, x0 + w * 2 - 4, 36, w, 136, K, 0.0, True)
    f.text(x0 + w * 2 + w / 2 - 4, 194, "同一個週期：讀第 2 列、寫第 0 列", "key", "middle")
    f.text(20, 228, "一行陣列一塊 SRAM，一個週期剛好一讀一寫，用滿兩個埠，而且永遠不會同一列。", "lbl")
    f.text(20, 254, "存的是乘積的和；bias 等到全部加完、讀出來才加。這樣 32 位元就夠，不用為了第 33 個位元多放一塊。", "sm")
    f.text(20, 278, "超出 int32 沒有，是看加完 bias 的那個數，所以答案和以前一模一樣。", "sm")
    return f


def two_clocks():
    f = Fig(280, "給位址的一邊比做事的一邊早兩個週期；兩邊都不停，所以每一層只多等一次")
    x0, w = 200, 82
    front = ["載入", "載入", "載入", "流過", "流過", "排空", "下一塊", "下一塊"]
    f.text(20, 54, "前面：給位址", "key").text(20, 110, "後面：資料到了", "lbl")
    for t in range(10):
        f.text(x0 + w * t + w / 2 - 4, 24, str(t), "sm", "middle")
        a = front[t] if t < 8 else "…"
        block(f, x0 + w * t, 34, w - 8, 32, K if t < 8 else M, a, 0.4 if t < 8 else 0.05, "sm")
        b = front[t - 2] if t >= 2 else "等"
        block(f, x0 + w * t, 90, w - 8, 32, G if t >= 2 else BAD, b, 0.45 if t >= 2 else 0.3, "sm")
    f.arrow((x0 + 36, 68), (x0 + w * 2 + 30, 88))
    f.text(20, 158, "開頭等 2 個週期，之後一個接一個。前面開始排下一塊的位址時，後面還在收上一塊的尾巴。", "lbl")
    f.text(20, 186, "寫成電路就是同一組控制訊號多存兩排正反器：loading 給位址用，晚兩個週期的那一份給陣列用。", "sm")
    f.text(20, 220, "躲不掉的只有一處：再量化要讀累加器，而上一塊的最後一筆才剛寫進去，不能提早。每個輸出塊多 2 個週期。", "sm")
    f.text(20, 252, f"小 CNN：7 層各 2 個，13 個輸出塊各 2 個，池化與 ReLU 原本就有 1 個 → {C0} 變 {C1} 週期（＋{C1 / C0 - 1:.1%}）。", "key")
    return f


def result():
    f = Fig(366, "改前改後：記憶體的面積剩五分之一，時脈和一張影像的時間也好一點")
    names = (("u_ibuf", "輸入"), ("u_wbuf", "權重"), ("u_obuf", "輸出"), ("u_acc", "累加器"))
    old = dict(zip((n for n, _ in names), (OLD["memories_um2"][k] / 1e6 for k in ("u_ibuf", "u_wbuf", "u_obuf", "acc_ram"))))
    f.text(20, 26, "記憶體的面積（mm²，照比例畫）", "lbl")
    for i, (title, area, total) in enumerate((("以前：正反器", old, MEM0), ("現在：SRAM", AREA, MEM1))):
        y, x = 42 + 62 * i, 150
        f.text(20, y + 28, title, "sm")
        for (k, n), c in zip(names, (H, G, K, M)):
            a = area[k] * 17.6
            rect(f, x, y, a, 44, c, 0.45)
            if a > 60:
                f.text(x + a / 2, y + 28, f"{n} {area[k]:.1f}", "sm", "middle")
            x += a
        f.text(x + 10, y + 28, f"{total:.1f}", "ok" if i else "bad")
    f.text(330, 132, f"輸入 {AREA['u_ibuf']:.1f}、權重 {AREA['u_wbuf']:.1f}、輸出 {AREA['u_obuf']:.1f}、累加器 {AREA['u_acc']:.1f}", "sm")
    rows = (("運算邏輯", f"{OLD['logic_um2'] / 1e6:.3f} mm²", f"{NEW['logic_um2'] / 1e6:.3f} mm²", "多了轉位元組、先讀好、兩排控制的正反器"),
            ("最高時脈（典型）", f"{1000 / T0:.1f} MHz", f"{1000 / T1:.1f} MHz", "最長的換成再量化的乘法"),
            ("最高時脈（最慢的條件）", f"{1000 / OLD['paths_ns']['ss']['全部']:.1f} MHz", f"{1000 / NEW['paths_ns']['ss']['全部']:.1f} MHz", ""),
            ("小 CNN 一張", f"{C0} 週期", f"{C1} 週期", "等 SRAM 的 37 個週期"),
            ("一張要多久（典型）", f"{US0:.1f} µs", f"{US1:.1f} µs", "週期變多，但是每一個週期變短"))
    for i, (n, a, b, why) in enumerate(rows):
        y = 196 + 32 * i
        f.text(20, y, n, "sm").text(330, y, a, "mono", "end").text(350, y, "→", "sm").text(480, y, b, "key", "end").text(510, y, why, "sm")
    return f


def doubt():
    f = Fig(356, "時脈是建立在一個假設上的：SRAM 在下降緣之後幾奈秒出值。慢過 3.5 奈秒，它就是瓶頸")
    f.text(20, 26, "假設 SRAM 幾 ns 出值", "lbl").text(260, 26, "最高時脈", "lbl").text(620, 26, "一張影像", "lbl")
    for i, a in enumerate((0.5, 3, 4, 5, 6, 8)):
        y, t = 40 + 36 * i, clock_ns(a)
        us = t * C1 / 1000
        mine = a == 3
        say = {0.5: "附的時序檔寫的，只是公式估的", 3: "這一章用的"}.get(a, "")
        f.text(20, y + 20, f"{a:g} ns", "key" if mine else "mono").text(70, y + 20, say, "sm")
        rect(f, 290, y, 1000 / t * 2.3, 26, K if mine else H, 0.5)
        f.text(300 + 1000 / t * 2.3, y + 20, f"{1000 / t:.0f} MHz", "mono")
        rect(f, 620, y, us * 6, 26, OK if us < US0 else BAD, 0.45)
        f.text(630 + us * 6, y + 20, f"{us:.1f} µs", "mono")
    f.line((620 + US0 * 6, 36), (620 + US0 * 6, 40 + 36 * 6), dash=True)
    be = (US0 * 1000 / C1) / 2 - REST
    f.text(20, 282, f"虛線是上一章的 {US0:.1f} µs。SRAM 慢過 {be:.1f} ns，一張影像就會比以前慢；面積的好處不受影響。", "key")
    f.text(20, 310, "同一家族的 1 KB 那一塊有公開的實測：1.7 V 以上、34 MHz 以下沒有讀錯；測試含了晶片到接腳的線，看不出 SRAM 自己的極限。", "sm")
    f.text(20, 336, "所以這一章說得準的是面積和週期數；時脈要等有真的時序資料（或自己做電路模擬）才算數。", "sm")
    return f
