"""第 54 章的圖（把 DMA 視窗的檢查做進電路）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-npu)", "var(--c-host)", "var(--key)"
OK, BAD, MUTED = "var(--ok)", "var(--bad)", "var(--muted)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def block(f, x, y, w, h, color, text, op=0.4, cls="lbl", dash=False):
    rect(f, x, y, w, h, color, op, dash)
    f.text(x + w / 2, y + h / 2 + 5, text, cls, "middle")


def door():
    f = Fig(384, "以前檢查寫在包住電路的 C++ 外殼裡，做成晶片時只有電路會留下來，檢查就不見了；現在電路自己有一道")
    for y, title, inside in ((40, "第 50 章：門裝在外殼上", False), (224, "現在：門裝在電路上", True)):
        f.text(20, y - 14, title, "lbl")
        rect(f, 20, y, 640, 100, M, 0.12)
        f.text(36, y + 22, "C++ 外殼：暫存器、解析層紀錄", "sm")
        rect(f, 330, y + 14, 310, 72, G, 0.25)
        f.text(346, y + 38, "電路（rtl/）", "lbl")
        block(f, 520, y + 26, 104, 48, G, "DMA")
        gx = 486 if inside else 292
        rect(f, gx, y + 14 if inside else y + 32, 14, 72 if inside else 54, OK if inside else K, 0.8)
        f.text(gx + (-10 if inside else 7), y + (76 if inside else 24), "門", "ok" if inside else "key", "end" if inside else "middle")
        f.arrow((642, y + 50), (740, y + 50))
        block(f, 744, y + 14, 276, 72, H, "記憶體")
    f.text(20, 164, "做成晶片時，C++ 不會跟著去。留下來的電路，叫它搬哪裡就搬哪裡。", "bad")
    f.text(20, 350, "電路拿到位址與長度，自己跟 DMA_BASE、DMA_LIMIT 比，不通過就不向記憶體要任何東西。", "ok")
    f.text(20, 374, "暫存器和層紀錄的解析還在 C++ 裡（第 6 節）：這一章搬進電路的，只有這道門。", "sm")
    return f


def four():
    f = Fig(330, "啟動本來就固定花 4 個週期；電路用這 4 個週期各檢查一段：層紀錄、要搬的輸入、整個輸入、輸出。全部通過就接著搬，總共 62 個週期；有一段不通過，第 4 個週期就結束")
    names = ("層紀錄", "要搬的輸入", "整個輸入", "輸出")
    for y, title, last_ok in ((60, "四段都在視窗裡", True), (190, "輸出多 1 個位元組", False)):
        f.text(20, y - 14, title, "lbl")
        for i, n in enumerate(names):
            good = i < 3 or last_ok
            block(f, 20 + i * 124, y, 118, 44, OK if good else BAD, n, 0.3)
            f.text(79 + i * 124, y + 62, f"週期 {i}", "sm", "middle")
        if last_ok:
            for x, w, t, c in ((520, 130, "搬層紀錄", M), (654, 130, "搬輸入", M), (788, 80, "計算", G), (872, 148, "搬輸出", M)):
                block(f, x, y, w, 44, c, t, 0.3)
            f.text(1020, y + 62, "週期 61 做完", "sm", "end")
        else:
            block(f, 520, y, 500, 44, MUTED, "什麼都沒有發生：mem_req 一次都沒有舉起來", 0.05, "ok", True)
            f.text(520, y + 62, "done、refused 在週期 3 亮起；錯誤碼 5、CYCLES = 4", "sm")
    f.text(20, 290, "這 4 個週期以前只是在等（規格的 C_START）。把檢查放進去，好的那一層一個週期都不用多花。", "key")
    f.text(20, 316, "先全部查完才開始搬。邊搬邊查的話，發現輸出不行的時候，層紀錄和輸入都已經讀了。", "sm")
    return f


def circuit():
    f = Fig(330, "檢查的電路：一個四選一、一個加法、兩個比較、一個記住前面結果的正反器；四段輪流用同一組")
    f.box(20, 40, 180, 116, ("sm", "0  層紀錄"), ("sm", "1  要搬的輸入"), ("sm", "2  整個輸入"), ("sm", "3  輸出"), kind="host")
    f.text(110, 28, "啟動時記下的四段", "lbl", "middle")
    f.box(250, 60, 120, 76, ("lbl", "四選一"), ("mono", "start_cnt"), kind="npu", center=True)
    f.arrow((202, 98), (246, 98))
    f.box(430, 110, 170, 56, ("lbl", "起點 + 長度 − 1"), ("sm", "33 位元"), kind="npu", center=True)
    f.arrow((372, 110), (400, 110), (400, 138), (426, 138))
    f.box(660, 40, 160, 50, ("mono", "起點 ≥ BASE"), kind="npu", center=True)
    f.box(660, 114, 160, 50, ("mono", "尾巴 ≤ LIMIT"), kind="npu", center=True)
    f.arrow((372, 86), (400, 86), (400, 64), (656, 64))
    f.arrow((602, 138), (656, 138))
    f.box(880, 74, 140, 52, ("lbl", "都對？"), kind="npu", center=True)
    f.arrow((822, 64), (850, 64), (850, 90), (876, 90))
    f.arrow((822, 138), (850, 138), (850, 112), (876, 112))
    f.box(660, 214, 220, 56, ("mono", "outside"), ("sm", "前三段有沒有不對的"), kind="npu", center=True)
    f.arrow((950, 128), (950, 242), (884, 242))
    f.text(962, 190, "不對", "bad")
    f.box(330, 214, 250, 56, ("mono", "refused"), ("sm", "第 3 週期：前面或現在有不對"), kind="", center=True, stroke="bad")
    f.arrow((656, 242), (584, 242))
    f.text(20, 236, "這一層不做，", "lbl").text(20, 258, "回到閒著", "lbl")
    f.arrow((326, 242), (130, 242))
    f.text(20, 316, "四段各做一套也可以，要四個加法器、八個比較器。反正有 4 個週期，輪流用一套就好：用時間換面積。", "key")
    return f


def latch():
    f = Fig(330, "檢查和搬運如果各看一次接腳，中間被換掉就會搬到別的地方；啟動時先記進電路自己的正反器，之後都用這一份，外面怎麼換都沒有影響")
    f.text(20, 28, "各看一次接腳", "bad")
    for x, w, t, c in ((160, 200, "檢查：1200，可以", G), (364, 330, "搬層紀錄、搬輸入、計算", MUTED), (698, 322, "搬輸出：寫到 6660", BAD)):
        block(f, x, 44, w, 40, c, t, 0.35)
    f.text(20, 69, "電路", "lbl").text(20, 121, "接腳", "lbl")
    block(f, 160, 96, 330, 40, H, "輸出在 1200", 0.35); block(f, 494, 96, 526, 40, BAD, "換成 6660", 0.35)
    f.arrow((860, 94), (860, 87)); f.arrow((260, 94), (260, 87))
    f.text(20, 180, "啟動時記下來", "ok")
    for x, w, t, c in ((160, 200, "檢查：1200，可以", G), (364, 330, "搬層紀錄、搬輸入、計算", MUTED), (698, 322, "搬輸出：寫到 1200", OK)):
        block(f, x, 196, w, 40, c, t, 0.35)
    f.text(20, 221, "電路", "lbl").text(20, 273, "記下的", "lbl")
    block(f, 160, 248, 860, 40, OK, "輸出在 1200，這一層做完之前不會變", 0.2)
    f.arrow((860, 246), (860, 239)); f.arrow((260, 246), (260, 239))
    f.text(20, 316, "代價是 225 個正反器。原本只有約定「忙的時候接腳不能變」：斷言在模擬時盯得住，做成晶片就沒有人盯了。", "key")
    return f


def wrap():
    f = Fig(270, "起點 FFFFFF00、長度 512：32 位元加起來變成 000000FF，看起來比上限小；多留一個位元就看得出來超過了")
    f.text(20, 28, "起點 0xFFFF_FF00，長 512 個位元組，視窗全部打開（到 0xFFFF_FFFF）", "lbl")
    for y, t, v, note, c in ((56, "尾巴用 32 位元算", "  0000_00FF", "比上限小，放行。後半段會寫到位址 0 去", "bad"),
                             (126, "尾巴用 33 位元算", "1_0000_00FF", "比上限大，擋下", "ok")):
        f.box(20, y, 210, 50, ("lbl", t), center=True)
        f.arrow((232, y + 25), (276, y + 25))
        f.box(280, y, 220, 50, ("mono", "0x" + v.strip()), center=True, stroke=c)
        f.text(520, y + 30, note, c)
    f.text(20, 212, "第 50 章在 C++ 裡用 64 位元避開同一個錯。電路裡每一條線都要錢，多 1 個位元就夠。", "key")
    f.text(20, 240, "拿掉這個位元，Verilator 會先警告「last 的第 32 位元沒有人用」。要是連警告也躲過，還有專門的測試。", "sm")
    return f


def rows():
    f = Fig(300, "整個輸入 8 列，stride 是 3，只有前 7 列用得到，RTL 只搬 56 個位元組；規格說整個 64 個位元組都要在視窗裡，所以兩個長度都要檢查")
    f.text(20, 28, "輸入 8 × 8，1 × 1 的池化、stride 3", "lbl")
    for r in range(8):
        used = r in (0, 3, 6)
        rect(f, 20, 42 + r * 24, 240, 20, OK if used else M if r < 7 else MUTED, 0.45 if used else 0.2 if r < 7 else 0.05, r == 7)
        f.text(270, 57 + r * 24, f"第 {r} 列" + ("  用到" if used else ""), "sm")
    f.line((370, 42), (370, 206)); f.text(384, 128, "RTL 搬前 7 列，56 個", "lbl")
    f.line((560, 42), (560, 230)); f.text(574, 128, "規格檢查整個輸入，64 個", "lbl")
    f.text(574, 152, "C++ 的模型一直都是這樣查", "sm")
    f.text(20, 262, "只查要搬的：第 7 列在視窗外時，RTL 說好、模型說不行，兩邊對不起來。", "bad")
    f.text(20, 288, "只查整個：這個數字是 C++ 算的，萬一算小了，電路就搬出去了。所以兩個都查。", "key")
    return f


def who():
    f = Fig(390, "現在哪些檢查在電路裡、哪些還在 C++ 外殼裡")
    rect(f, 20, 40, 480, 290, M, 0.1); rect(f, 540, 40, 480, 290, G, 0.15)
    f.text(260, 28, "還在 C++ 外殼", "lbl", "middle").text(780, 28, "在電路裡", "lbl", "middle")
    left = (("DMA_BASE、DMA_LIMIT 這兩個暫存器", "忙的時候不能改、重設回全開"),
            ("讀層紀錄之前：在不在視窗裡", "這時讀的人是 C++，所以 C++ 自己先查"),
            ("種類、長度、形狀、放不放得進緩衝區", "錯誤碼 2、3、4、7"),
            ("是不是 RAM、對齊", "錯誤碼 5"))
    for i, (a, b) in enumerate(left):
        f.box(36, 54 + i * 68, 448, 58, ("lbl", a), ("sm", b), kind="model")
    right = (("四段都在視窗裡，才開始搬", "不通過時亮 refused，外殼把它換成錯誤碼 5"), ("被擋下時不碰記憶體、4 個週期結束", "上一層的溢位也不會算進來"))
    for i, (a, b) in enumerate(right):
        f.box(556, 54 + i * 68, 448, 58, ("lbl", a), ("sm", b), kind="npu")
    f.text(556, 220, "斷言（只在模擬時有）：真的送上匯流排的", "sm").text(556, 242, "每一個位元組，都再和視窗比一次。", "sm")
    f.text(20, 358, "要整顆都做成電路，還差一個讀層紀錄的前端，那是另一個題目（決策 D82）。", "key")
    f.text(20, 382, "在那之前，層紀錄的長度是 C++ 告訴電路的；電路保證的是：不管告訴它什麼，它都不會搬到視窗外。", "sm")
    return f

