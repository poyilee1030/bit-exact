"""第 55 章的圖（合成：這顆 NPU 有多大、能跑多快）。數字讀 docs/_src/runs/step55/ 裡 scripts/synth.py 印的那一份。"""
import json
from pathlib import Path

from svgkit import Fig

RUNS = Path(__file__).resolve().parent.parent / "runs" / "step55"
NOW, BEFORE = (json.loads((RUNS / f"{n}.json").read_text()) for n in ("now", "before"))
M, G, H, K = "var(--c-model)", "var(--c-npu)", "var(--c-host)", "var(--key)"
OK, BAD, MUTED = "var(--ok)", "var(--bad)", "var(--muted)"
DIV, REQ, POOL, MAC, ACC = "平均池化的除法", "再量化", "池化，不含除法", "輸入：位址 → IBUF → 乘加", "累加"
TT, SS = NOW["paths_ns"]["tt"], NOW["paths_ns"]["ss"]


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:.1f}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def block(f, x, y, w, h, color, text, op=0.4, cls="lbl", dash=False):
    rect(f, x, y, w, h, color, op, dash)
    f.text(x + w / 2, y + h / 2 + 5, text, cls, "middle")


def mhz(ns):
    return f"{1000 / ns:.0f} MHz"


def tools():
    f = Fig(300, "RTL 經過 Yosys 變成一張元件清單，再交給 OpenSTA 算每一條路要走多久；像 C++ 的編譯，差別是輸出變成真的元件")
    f.text(20, 26, "你熟悉的 C++", "lbl")
    for x, w, t in ((20, 200, "main.cpp"), (420, 200, "組合語言"), (820, 200, "執行時間")):
        block(f, x, 40, w, 48, H, t, 0.3)
    f.arrow((224, 64), (416, 64)).arrow((624, 64), (816, 64))
    f.text(320, 56, "g++", "sm", "middle").text(720, 56, "跑一次，量時間", "sm", "middle")
    f.text(20, 142, "這一章", "lbl")
    for x, w, t in ((20, 200, "rtl/*.sv"), (420, 200, "元件清單（網表）"), (820, 200, "最長的一條要幾 ns")):
        block(f, x, 156, w, 48, G, t, 0.3)
    f.arrow((224, 180), (416, 180)).arrow((624, 180), (816, 180))
    f.text(320, 172, "Yosys：合成", "key", "middle").text(720, 172, "OpenSTA：把每條路加總", "key", "middle")
    block(f, 420, 240, 200, 44, M, "元件庫（130 奈米）", 0.25)
    f.arrow((520, 238), (520, 208))
    f.text(640, 258, "晶圓廠提供的「指令集」：每一種元件多大、訊號過去要多久", "sm")
    f.text(640, 278, "用的是公開授權的 SkyWater 130（Apache 2.0）", "sm")
    return f


def cells():
    f = Fig(250, "元件庫裡的幾種元件，照實際面積的比例畫：反相器與 NAND 3.8 平方微米，互斥或 8.8，正反器 20，會保持舊值的正反器 30")
    x, scale = 30, 26
    for name, area, what, color in (("NAND", 3.75, "兩個輸入的 NAND", G), ("XOR", 8.76, "加法器的主角", G), ("四選一", 26.28, "一個位元，4 選 1", M),
                                    ("正反器", 20.02, "記住 1 個位元", K), ("正反器＋保持", 30.03, "不寫的時候保持舊值", K)):
        h = 3.2 * scale * 0.62
        w = area / 3.2 * scale * 0.62 * 1.0
        rect(f, x, 60, w, h, color, 0.45)
        f.text(x, 48, name, "lbl").text(x, 60 + h + 20, f"{area:.1f} µm²", "mono").text(x, 60 + h + 40, what, "sm")
        x += max(w, 150) + 46
    f.text(20, 196, "每一種元件一樣高、寬度不同，像磚塊一樣排成一列一列；面積就是把磚塊加起來。", "sm")
    f.text(20, 220, "記住 1 個位元要 30 µm²，做一次 NAND 只要 3.8 µm²：記憶比計算貴得多，等一下會看到後果。", "key")
    return f


def scale():
    mem = NOW["memories_um2"]
    logic = NOW["logic_um2"] / 1e6
    names = {"u_ibuf": "IBUF 8 KB（8 個讀取埠）", "u_wbuf": "WBUF 8 KB（20 個讀取埠）", "u_obuf": "OBUF 8 KB（8 個讀取埠）", "acc_ram": "累加器"}
    f = Fig(360, "照比例畫的面積：運算邏輯只有一小塊，用正反器做的緩衝區大了幾十倍")
    side = 48.0  # 1 mm = 48 px
    x = 20
    for key in ("u_ibuf", "u_wbuf", "u_obuf", "acc_ram"):
        a = mem[key] / 1e6
        w = a ** 0.5 * side
        rect(f, x, 250 - w, w, w, M, 0.3)
        f.text(x, 272, names[key], "sm").text(x, 292, f"{a:.1f} mm²", "lbl")
        x += max(w, 190) + 22
    w = logic ** 0.5 * side
    rect(f, 912, 250 - w, w, w, G, 0.7)
    f.text(1020, 272, "全部的運算", "key", "end").text(1020, 292, f"{logic:.2f} mm²", "lbl", "end")
    total = sum(mem.values()) / 1e6
    f.text(20, 326, f"記憶體一共 {total:.1f} mm²，是運算的 {total / logic:.0f} 倍。這不是 NPU 真的該有的大小：", "bad")
    f.text(20, 348, "RTL 的寫法要求「同一個週期讀好幾個不相干的位址」，普通的 SRAM 做不到，只剩正反器加一大堆選擇器。", "sm")
    return f


NAMES = {"requant": ("再量化 × 8", G), "pe": ("乘加 × 64", G), "ppu_div": ("平均池化的除法 × 8", BAD), "ppu": ("池化的其他部分", G), "addr_gen": ("位址產生", M),
         "npu_compute": ("計算的控制與參數", M), "sat_clamp": ("夾值 × 16", G), "acc_bank": ("累加的加法", G), "npu_core": ("最上層的控制", M),
         "skew_delay": ("輸入的延遲線", M), "gemm": ("矩陣乘法的控制", M), "dma": ("DMA", H), "dma_window": ("DMA 的窗口檢查", K), "gemm_ctrl": ("迴圈的計數器", M)}


def modules():
    rows = [(NAMES[k], v["own_um2"]) for k, v in sorted(NOW["modules"].items(), key=lambda kv: -kv[1]["own_um2"]) if k in NAMES]
    f = Fig(60 + 26 * len(rows) + 34, "運算邏輯的面積分在哪裡：再量化與乘加各佔三成多，平均池化的除法約一成，窗口檢查不到百分之一")
    total = NOW["logic_um2"]
    f.text(20, 26, f"運算邏輯 {total / 1e6:.2f} mm²，{NOW['cells'] / 10000:.1f} 萬個元件", "lbl")
    for i, ((name, color), a) in enumerate(rows):
        y = 44 + 26 * i
        f.text(20, y + 15, name, "sm")
        rect(f, 210, y, max(a / rows[0][1] * 620, 1.5), 19, color, 0.5)
        f.text(220 + a / rows[0][1] * 620, y + 15, f"{a / total:.1%}　{a / 1e6:.3f} mm²", "sm")
    f.text(20, 44 + 26 * len(rows) + 28, "8 個再量化單元比 64 個乘加還大：每一個裡面都有一個 32 × 32 位元的乘法器，乘加只有 8 × 9。", "key")
    return f


def clock():
    f = Fig(290, "時脈的一格要能裝下最長的那一條路：訊號從一排正反器出發，經過中間的元件，在下一個上升緣之前到達另一排正反器")
    for x, t in ((20, "正反器"), (900, "正反器")):
        block(f, x, 44, 120, 150, K, t, 0.35)
    for y, n, t, c in ((54, 3, "短的路：早就到了，等著", OK), (104, 6, "中等的路", G), (154, 12, "最長的路：全部的人都在等它", BAD)):
        w = 740 / 12
        for i in range(n):
            rect(f, 150 + i * w, y, w - 8, 26, c, 0.45)
        f.text(156 + n * w, y + 18, t if n < 12 else "", "ok" if c == OK else "sm")
        if n < 12:
            f.arrow((156 + n * w + 13 * len(t), y + 13), (896, y + 13), dash=True)
    f.text(520, 212, "最長的路：全部的人都在等它", "bad", "middle")
    f.arrow((80, 244), (960, 244))
    f.text(80, 234, "這個上升緣出發", "sm").text(960, 234, "下一個上升緣之前要到", "sm", "end")
    f.text(520, 272, "時脈的一格 = 最長的那一條。一條 70 ns 的路，讓整顆晶片最快只能 1000 ÷ 70 ≈ 14 MHz。", "key", "middle")
    return f


def merged(name):
    """一條路切成幾段有意義的名字。"""
    label = {"u_ppu": "池化", "u_ibuf": "IBUF", "u_ppu/ppu_div": "除法", "": "", "u_wbuf": "WBUF"}
    out = []
    for where, t in NOW["detail_tt"][name]["segments"]:
        n = label.get(where)
        if n is None:
            n = "累加器" if where.endswith(".mem") else "再量化" if "u_requant" in where else "控制" if where.endswith(("u_ctrl", "u_addr", "u_compute", "u_gemm")) \
                else "乘加" if where.endswith(("u_pe", "u_skew")) else "累加" if where.endswith("u_acc") else where
        if out and (n in ("", out[-1][0])):
            out[-1][1] += t
        else:
            out.append([n, t])
    rest = TT[name] - sum(t for _, t in out)
    return [*out, ["寫入前的準備", rest]]


def longest():
    f = Fig(300, "最長的一條路：同一個週期裡算位址、讀 IBUF、加總、除法、夾值再寫進 OBUF，其中除法佔了大部分")
    parts, x, width = merged(DIV), 20, 1000 / TT[DIV]
    f.text(20, 26, f"平均池化的最後一格：全部要在同一個週期做完，{TT[DIV]:.1f} ns", "lbl")
    names = ["算位址", "讀 IBUF", "加總、四捨五入", "除法", "加 zero point、夾值", "OBUF 寫入"]
    colors = [M, H, G, BAD, G, H]
    for i, ((_, t), n, c) in enumerate(zip(parts, names, colors)):
        w = t * width
        rect(f, x, 50, w - 2, 70, c, 0.5)
        f.text(x + w / 2, 90, f"{t:.1f}", "lbl", "middle")
        if n == "除法":
            f.text(x + w / 2, 142, "除法：22 位元 ÷ 14 位元，一個週期除完", "bad", "middle")
        else:
            ly = 162 + 22 * (i if i < 3 else i - 3)
            f.line((x + w / 2, 122), (x + w / 2, ly - 12))
            f.text(x + w / 2 + (6 if i < 3 else -6), ly, n, "sm", "start" if i < 3 else "end")
        x += w
    f.text(20, 254, "除法像直式：商的每一個位元都要「減減看，夠不夠減」，下一個位元要等上一個算完，所以是一長串，沒辦法同時做。", "sm")
    f.text(20, 280, "小 CNN 一張影像只有 8 個週期用到這個除法，其他兩千多個週期卻都得陪它跑這麼慢。", "key")
    return f


def ladder():
    rows = [(DIV, "平均池化的除法", BAD), (REQ, "再量化（32 × 32 的乘法加移位）", BAD), (POOL, "池化，不含除法", K), (MAC, "位址 → IBUF → 乘加", G), (ACC, "乘加 → 累加", G),
            ("權重：位址 → WBUF → 暫存器", "位址 → WBUF → 權重暫存器", G), ("DMA 的窗口檢查", "DMA 的窗口檢查", G), ("輸出：DMA → OBUF → 匯流排", "DMA → OBUF → 匯流排", G), ("乘加陣列自己", "乘加陣列自己", G)]
    rows.sort(key=lambda r: -TT[r[0]])
    f = Fig(66 + 32 * len(rows) + 48, "各段最長的路與它單獨時的最高時脈：除法、再量化、池化、輸入讀取依序是瓶頸")
    f.text(20, 26, "每一種路，最長的那一條（典型條件）", "lbl").text(1020, 26, "如果它是最慢的，全晶片能跑", "sm", "end")
    for i, (key, name, c) in enumerate(rows):
        y, t = 44 + 32 * i, TT[key]
        f.text(20, y + 17, name, "sm")
        rect(f, 250, y, t / TT[DIV] * 600, 24, c, 0.5)
        f.text(260 + t / TT[DIV] * 600, y + 17, f"{t:.1f} ns", "mono").text(1020, y + 17, mhz(t), "lbl", "end")
    y = 44 + 32 * len(rows) + 28
    f.text(20, y, f"修好第 1 名，第 2 名就變成瓶頸：{mhz(TT[DIV])} → {mhz(TT[REQ])} → {mhz(TT[POOL])} → {mhz(TT[MAC])}。", "key")
    f.text(20, y + 22, "先修後面的沒有用：再量化切得再漂亮，只要除法還在，時脈一點都不會變。", "sm")
    return f


def corners():
    f = Fig(236, "同一個電路在兩種條件下的最高時脈：典型的晶片、室溫；和慢的晶片、高溫、低電壓，慢了一倍")
    f.text(20, 26, "同一張元件清單，換一份元件庫的時間表", "lbl")
    for y, name, what, t, c in ((46, "典型（tt）", "普通的晶片、25 °C、1.8 V", TT[DIV], G), (116, "最慢（ss）", "偏慢的晶片、100 °C、1.6 V", SS[DIV], BAD)):
        f.text(20, y + 20, name, "lbl").text(20, y + 42, what, "sm")
        rect(f, 230, y, t / SS[DIV] * 560, 46, c, 0.45)
        f.text(244, y + 29, f"{t:.0f} ns", "lbl").text(1020, y + 29, f"{1000 / t:.1f} MHz", "lbl", "end")
    f.text(20, 196, "晶片每一顆都不完全一樣，熱的時候、電壓掉的時候更慢。要賣的產品得在最慢的條件下也能動，", "sm")
    f.text(20, 218, "所以規格書上寫的時脈，要看下面那一條，不是上面那一條。", "key")
    return f


def window():
    f = Fig(270, "Step 54 前後比較：窗口檢查讓運算邏輯多了約百分之一，自己的路也不是瓶頸")
    added = NOW["modules"]["dma_window"]["own_um2"] + NOW["modules"]["npu_core"]["own_um2"] - BEFORE["modules"]["npu_core"]["own_um2"]
    f.text(20, 26, "面積", "lbl")
    full = NOW["logic_um2"]
    rect(f, 20, 40, 900 * BEFORE["logic_um2"] / full, 44, G, 0.35)
    f.text(36, 67, f"Step 54 之前的運算邏輯 {BEFORE['logic_um2'] / 1e6:.3f} mm²", "lbl")
    rect(f, 20 + 900 * (1 - added / full) + 4, 40, 900 * added / full, 44, K, 0.8)
    f.text(1020, 67, f"＋{added / 1e6:.3f}", "key", "end")
    f.text(20, 106, f"檢查的電路 {NOW['modules']['dma_window']['own_um2']:,} µm²，記下位址、長度、視窗的正反器與選擇器 "
                    f"{added - NOW['modules']['dma_window']['own_um2']:,} µm²，合計約 {added / full:.1%}。", "sm")
    f.text(20, 146, "時間", "lbl")
    t, base = TT["DMA 的窗口檢查"], TT[DIV]
    rect(f, 20, 160, 900, 22, BAD, 0.2)
    rect(f, 20, 160, 900 * t / base, 22, K, 0.8)
    f.text(1020, 176, f"{t:.1f} ns", "key", "end").text(560, 176, f"時脈的一格（{base:.0f} ns，除法決定的）", "sm", "middle")
    f.text(20, 210, f"就算除法和再量化都修好，它還排在輸入、權重與累加後面：單獨可以跑到 {mhz(t)}。", "sm")
    f.text(20, 246, "保護的代價：週期數 0、時脈 0、面積約 1%。記憶體完全沒有變。", "ok")
    return f


def trust():
    f = Fig(300, "數字可以相信到哪裡：元件的面積與延遲是量的，拉線、時脈樹、擺放沒有算，所以真的晶片會更大更慢")
    cols = ((20, OK, "這一章真的量了", ("每一個元件的面積", "元件的延遲，含接了幾個輸入", "兩種條件（典型、最慢）", "網表算的答案和 RTL 一樣", "記憶體：照正反器真的合成一次")),
            (364, BAD, "沒有算進去", ("元件之間的拉線：真的晶片會更慢", "時脈怎麼送到每個正反器", "擺放：磚塊之間要留空，會更大", "耗電、漏電", "可測試電路、接腳、電源")),
            (708, K, "所以怎麼用", ("看比例與排名，不看絕對值", "同一套設定才能互相比", "差 2%（面積）、5%（時間）以內算雜訊", "換製程要重跑，不能直接除", "真的要投片：接著做擺放與拉線")))
    for x, c, title, items in cols:
        rect(f, x, 20, 326, 230, c, 0.12)
        f.text(x + 16, 48, title, "lbl")
        for i, t in enumerate(items):
            f.text(x + 16, 80 + 34 * i, "・" + t, "sm")
    f.text(20, 280, "再量化單元一個字都沒改，Step 54 前後量到的面積卻差了 2%：別的地方改了一點，工具的結果就跟著動。", "key")
    return f
