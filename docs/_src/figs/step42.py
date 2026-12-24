"""第 42 章的圖（匯流排仲裁）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"
CORE, DMA, IDLE = M, "var(--c-npu)", "var(--line)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def place():
    f = Fig(290, "核心與 NPU 的 DMA 都把要求送到仲裁器，仲裁器一次放一筆過去，後面是原本的位址解碼與裝置。取指令走另一條路，不用排隊")
    f.box(20, 40, 190, 60, ("lbl", "核心"), ("sm", "讀寫資料"), stroke="c-model", center=True)
    f.box(20, 150, 190, 60, ("lbl", "NPU 的 DMA"), ("sm", "一筆最多 16 個週期"), stroke="c-npu", center=True)
    f.box(360, 60, 200, 130, ("lbl", "ArbiterTlm"), ("sm", "一次一筆，其他的等"), stroke="key", center=True)
    f.box(660, 90, 130, 70, ("lbl", "BusTlm"), ("sm", "查位址表"), center=True)
    f.box(880, 90, 140, 70, ("lbl", "RAM、裝置"), center=True)
    f.arrow((212, 70), (358, 95)).arrow((212, 180), (358, 155)).arrow((562, 125), (658, 125)).arrow((792, 125), (878, 125))
    f.text(285, 60, "要求", "sm", "middle").text(285, 196, "要求", "sm", "middle")
    f.raw(f'<path d="M60 38 V18 H725 V88" fill="none" stroke="{IDLE}" stroke-width="2" stroke-dasharray="5 4"/>').text(400, 36, "取指令：不排隊（假設核心有自己的指令記憶體）", "sm", "middle")
    f.text(20, 250, "後面兩格和上一章完全一樣。只是在中間插一個人，決定現在輪到誰。", "key")
    f.text(20, 276, "取指令如果也要排，核心每個週期都要用匯流排，DMA 幾乎搬不動。", "sm")
    return f


def why():
    f = Fig(330, "LT：DMA 從第 1 週期用到第 7 週期，核心在第 3 週期也用，兩筆疊在一起，沒有人發現。AT：核心要等 DMA 做完，等了 5 個週期，第 8 週期才用")
    x0, w = 200, 58
    for r, (name, sub) in enumerate((("LT", "上一章"), ("AT", "這一章"))):
        y = 34 + r * 130
        f.text(20, y + 30, name, "lbl").text(60, y + 30, sub, "sm")
        f.text(190, y + 22, "DMA", "sm", "end").text(190, y + 66, "核心", "sm", "end")
        rect(f, x0 + 1 * w, y, 7 * w - 4, 34, DMA, 0.5)
        f.text(x0 + 4.5 * w, y + 22, "一筆 7 個週期", "lbl", "middle")
        if r == 0:
            rect(f, x0 + 3 * w, y + 44, w - 4, 34, CORE, 0.6)
            f.text(x0 + 4 * w + 8, y + 66, "同時用？沒有人說不行", "sm")
        else:
            rect(f, x0 + 3 * w, y + 44, 5 * w - 4, 34, CORE, 0.12, True)
            f.text(x0 + 5.5 * w, y + 66, "等 5 個週期", "key", "middle")
            rect(f, x0 + 8 * w, y + 44, w - 4, 34, CORE, 0.6)
    for i in range(0, 11):
        f.text(x0 + i * w + w / 2, 272, str(i), "sm", "middle")
    f.text(20, 272, "週期", "sm")
    f.text(20, 304, "b_transport 是一次函式呼叫：從頭走到尾，中間沒有機會問「現在有別人在用嗎」。", "key")
    f.text(20, 324, "所以把一筆拆成好幾個時刻，中間才插得進別人。", "sm")
    return f


def phases():
    f = Fig(360, "一筆交易的四個階段：BEGIN_REQ 核心送出要求；中間等別人；END_REQ 輪到了；BEGIN_RESP 做完；END_RESP 收到，封包可以回收")
    f.text(130, 30, "核心", "lbl", "middle").text(690, 30, "ArbiterTlm", "lbl", "middle")
    for x in (130, 690):
        f.raw(f'<path d="M{x} 40 V300" stroke="{IDLE}" stroke-width="2"/>')
    f.arrow((130, 66), (688, 66)).text(410, 58, "BEGIN_REQ：我要用", "lbl", "middle")
    f.arrow((690, 150), (132, 150)).text(410, 142, "END_REQ：輪到你了", "lbl", "middle")
    f.arrow((690, 220), (132, 220)).text(410, 212, "BEGIN_RESP：做完了，資料在封包裡", "lbl", "middle")
    f.arrow((130, 262), (688, 262)).text(410, 254, "END_RESP：收到", "lbl", "middle")
    rect(f, 700, 70, 18, 76, K, 0.35)
    f.text(730, 100, "等：別人在用", "key").text(730, 120, "統計的「等了幾個週期」", "sm")
    rect(f, 700, 152, 18, 66, M, 0.5)
    f.text(730, 180, "佔用匯流排", "lbl").text(730, 200, "內容在這時候讀寫", "sm")
    rect(f, 100, 66, 14, 196, G, 0.4)
    f.text(20, 160, "封包", "sm").text(20, 178, "不能", "sm").text(20, 196, "回收", "sm")
    f.text(20, 326, "每一個箭頭都是一次 nb_transport 呼叫，馬上回來，不會卡住。要等的是核心自己：wait(做完的事件)。", "key")
    f.text(20, 350, "這裡 END_RESP 直接用回傳值回答，少一次呼叫；標準允許這樣做。", "sm")
    return f


def _line(f, y, name, sub, slots, waits):
    x0, w = 170, 62
    f.text(20, y + 16, name, "lbl").text(20, y + 34, sub, "mono")
    for a, b, n in slots:
        rect(f, x0 + a * w, y, (b - a + 1) * w - 4, 36, CORE if n[0] == "C" else DMA, 0.55)
        f.text(x0 + (a + b + 1) * w / 2 - 2, y + 23, n, "lbl", "middle")
    for k, (a, b, n) in enumerate(waits):
        yy = y + 46 + k * 22
        rect(f, x0 + a * w, yy, (b - a) * w - 4, 16, CORE if n[0] == "C" else DMA, 0.1, True)
        f.text(x0 + (b) * w + 4, yy + 13, f"{n} 等 {b - a}", "sm")


def timeline():
    f = Fig(350, "手算的時間軸。固定優先權：D1 用第 0 到 4 週期，C1、C2、C3 用 5、6、7，D2 等了 3 個週期才用 8 到 12。輪流：D1、C1、D2（只等 1）、C2（等 5）、C3")
    x0, w = 170, 62
    for i in range(13):
        f.text(x0 + i * w + w / 2, 20, str(i), "sm", "middle")
    f.text(20, 20, "週期", "sm")
    _line(f, 34, "固定優先權", "fixed", ((0, 4, "D1"), (5, 5, "C1"), (6, 6, "C2"), (7, 7, "C3"), (8, 12, "D2")), ((2, 5, "C1"), (5, 8, "D2")))
    _line(f, 170, "輪流", "rr", ((0, 4, "D1"), (5, 5, "C1"), (6, 10, "D2"), (11, 11, "C2"), (12, 12, "C3")), ((2, 5, "C1"), (5, 6, "D2"), (6, 11, "C2")))
    f.text(20, 304, "兩種都在第 12 週期做完。仲裁不會讓匯流排變快，只決定誰等。", "key")
    f.text(20, 330, "C 是核心（一筆 1 個週期），D 是 DMA（一筆 5 個週期）；虛線是在等。先在規格裡手算，測試再逐筆比。", "sm")
    return f


def cost():
    f = Fig(300, "三種韌體在匯流排上等的週期。輪詢：核心等 45400、DMA 等 2100；中斷加 wfi：都是 0；FreeRTOS 有背景工作：核心等 45591、DMA 等 9550")
    rows = (("輪詢", "一直讀 STATUS", 45400, 2100), ("中斷＋wfi", "核心在睡", 0, 0), ("FreeRTOS＋背景工作", "核心在忙別的", 45591, 9550))
    k = 0.013
    f.text(260, 24, "100 張圖，在等的週期", "lbl")
    for i, (n, s, c, d) in enumerate(rows):
        y = 40 + i * 66
        f.text(20, y + 20, n, "lbl").text(20, y + 40, s, "sm")
        rect(f, 260, y, max(c * k, 2), 22, CORE, 0.55)
        f.text(270 + c * k, y + 16, f"核心 {c}", "sm")
        rect(f, 260, y + 27, max(d * k, 2), 22, DMA, 0.55)
        f.text(270 + d * k, y + 43, f"DMA {d}", "sm")
    f.text(20, 258, "等 NPU 的時候什麼都不碰，就沒有人搶。輪詢不只浪費核心，還會擋到正在幫你做事的 DMA。", "key")
    f.text(20, 284, "核心等得多，是因為 DMA 一筆最長 16 個週期，核心撞上了就要等它做完。", "sm")
    return f


def width():
    f = Fig(270, "一張圖的 NPU 週期。寬 4：計算 1562、搬運 1048、固定的等待 364，共 2974。寬 8：527，共 2453。寬 16：266，共 2192")
    k = 0.27
    for i, (w, t) in enumerate(((4, 1048), (8, 527), (16, 266))):
        y = 24 + i * 54
        f.text(20, y + 24, f"寬 {w} 位元組", "lbl")
        x = 160
        for v, c, n in ((1562, M, "計算"), (t, DMA, "搬運"), (364, IDLE, "固定")):
            rect(f, x, y, v * k - 3, 36, c, 0.5)
            f.text(x + v * k / 2, y + 23, f"{n} {v}" if v > 300 else str(v), "sm", "middle")
            x += v * k
        f.text(x + 8, y + 23, str(1562 + t + 364), "lbl")
    f.text(20, 214, "寬 8 時計算佔 64 %：瓶頸在計算。再加寬一倍只快 11 %，不如把陣列用滿一點。", "key")
    f.text(20, 240, "寬 4 時搬運加上固定的等待佔 47 %，兩邊就差不多了。一張圖的 NPU 週期；沒有人搶。", "sm")
    return f
