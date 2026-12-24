"""第 25 章的圖（PPU、DMA 與一整層）。週期數照規格第 5、9 節算出來。"""
from svgkit import Fig

LAYERS = [("conv2d", 236, (220, 64, 512)), ("max_pool", 64, (36, 512, 128)), ("depthwise", 736, (220, 128, 128)), ("relu", 16, (8, 128, 128)),
          ("conv2d", 108, (372, 128, 256)), ("avg_pool", 32, (36, 256, 64)), ("fully_connected", 370, (792, 64, 10))]
BEATS = [sum((n + 7) // 8 for n in b) for _, _, b in LAYERS]
WAIT = 4 + 3 * 16
TOTAL = [c + b + WAIT for (_, c, _), b in zip(LAYERS, BEATS)]
assert TOTAL == [388, 201, 848, 101, 255, 129, 531] and sum(TOTAL) == 2453
assert sum(sum(b) for _, _, b in LAYERS) == 4190


def rect(f, x, y, w, h, color, op=0.55):
    f.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="3" fill="{color}" opacity="{op}"/>')


def top():
    f = Fig(390, "NPU 的最上層。外部記憶體經過 DMA 進出。DMA 把層紀錄裡的參數與權重放進 WBUF，把輸入放進 IBUF。計算有兩個單元：矩陣乘法 npu_compute 用 IBUF 與 WBUF，"
                 "後處理單元 ppu 只用 IBUF，一層只用其中一個，結果都寫進 OBUF，再由 DMA 搬回外部記憶體")
    f.box(20, 150, 130, 90, ("lbl", "外部記憶體"), ("sm", "測試扮演"), kind="model", center=True)
    f.box(230, 150, 130, 90, ("lbl", "dma"), ("sm", "一個，輪流用"), kind="npu", center=True)
    f.box(440, 60, 130, 70, ("lbl", "WBUF"), ("sm", "參數、權重"), kind="npu", center=True)
    f.box(440, 190, 130, 70, ("lbl", "IBUF"), ("sm", "輸入"), kind="npu", center=True)
    f.box(660, 60, 170, 90, ("lbl", "npu_compute"), ("sm", "第 24 章"), kind="npu", center=True)
    f.box(660, 190, 170, 90, ("lbl", "ppu"), ("sm", "池化、ReLU"), kind="npu", center=True)
    f.box(900, 125, 120, 90, ("lbl", "OBUF"), ("sm", "輸出"), kind="npu", center=True)
    f.arrow((150, 185), (228, 185)).arrow((230, 215), (152, 215))
    f.arrow((360, 175), (400, 175), (400, 95), (438, 95)).arrow((360, 215), (438, 215))
    f.arrow((570, 95), (658, 95)).arrow((570, 210), (615, 210), (615, 125), (658, 125)).arrow((570, 235), (658, 235))
    f.arrow((830, 105), (865, 105), (865, 155), (898, 155)).arrow((830, 235), (865, 235), (865, 185), (898, 185))
    f.arrow((960, 215), (960, 320), (295, 320), (295, 242)).text(630, 312, "搬輸出", "sm", "middle")
    f.text(20, 352, "npu_compute 和 ppu 一層只用一個，所以 IBUF 的位址與 OBUF 的寫入各接一個二選一。", "sm")
    f.text(20, 376, "控制只有一個狀態機：啟動 → 讀紀錄 → 讀輸入 → 計算 → 寫輸出，前一段的最後一個週期決定下一段。", "sm")
    return f


def handshake():
    f = Fig(330, "一次搬 20 個位元組的交握。mem_req 從第 0 個週期舉到第 18 個週期。前 16 個週期 mem_ack 是 0，都在等。第 16、17、18 個週期 mem_ack 是 1，各搬一筆，"
                 "第三筆只有 4 個位元組有效，也是最後一筆。總共 19 個週期")
    x0, w = 130, 44
    f.text(20, 26, "搬 20 個位元組：16 ＋ ceil(20 ÷ 8) ＝ 19 個週期", "lbl")

    def wave(y, name, bits):
        f.text(20, y + 24, name, "mono")
        d, last = [], None
        for i, b in enumerate(bits):
            yy = y + (6 if b else 30)
            if last is None:
                d.append(f"M{x0} {yy}")
            elif last != b:
                d.append(f"L{x0 + i * w} {y + (6 if last else 30)} L{x0 + i * w} {yy}")
            d.append(f"L{x0 + (i + 1) * w} {yy}")
            last = b
        f.raw(f'<path d="{" ".join(d)}" fill="none" stroke="var(--c-npu)" stroke-width="2"/>')
    cols = ["0", "1", "2", "…", "14", "15", "16", "17", "18", "19"]
    for i, c in enumerate(cols):
        f.text(x0 + i * w * 2 + w, 58, c, "sm", "middle")
    dbl = lambda bits: [b for b in bits for _ in (0, 1)]
    wave(70, "mem_req", dbl([1] * 9 + [0]))
    wave(120, "mem_ack", dbl([0] * 6 + [1] * 3 + [0]))
    for i, s in enumerate(("0–7", "8–15", "16–19")):
        f.box(x0 + (6 + i) * w * 2 + 3, 170, w * 2 - 6, 34, ("mono", s), kind="npu", center=True)
    f.text(20, 192, "搬哪幾個", "sm")
    f.box(20, 226, 490, 80, ("lbl", "mem_req：我要搬"), ("sm", "DMA 舉起來就不放，連同位址、方向、總長度，"), ("sm", "直到最後一筆搬完。"), kind="npu")
    f.box(530, 226, 490, 80, ("lbl", "mem_ack：這個週期搬一筆"), ("sm", "由記憶體決定。等 16 個週期是記憶體的事，"), ("sm", "換成快一點的記憶體，DMA 一個字都不用改。"), kind="model")
    return f


def strobe():
    f = Fig(330, "每一筆 8 個位元組，哪幾個有效。寫 20 個位元組分三筆，最後一筆只有前 4 個有效，其他 4 個不能寫，否則會蓋掉後面別人的資料。"
                 "讀第 0 層的層紀錄時，前 52 個位元組是標頭，不存進 WBUF，所以第 6 筆只存後 4 個，從 WBUF 的位址 0 開始")
    f.text(20, 26, "寫 20 個位元組：mem_strb 說哪幾個有效", "lbl")
    f.grid(20, 40, [[str(b * 8 + i) if b * 8 + i < 20 else "不寫" for i in range(8)] for b in range(3)], cw=52, ch=36,
           names=[f"第 {b} 筆" for b in range(3)], name_w=70, ok={(b, i) for b in range(3) for i in range(8) if b * 8 + i < 20},
           bad={(2, i) for i in range(4, 8)})
    f.text(20, 186, "少了這個記號，就會蓋掉輸出區後面的 4 個位元組。", "bad")
    f.text(560, 26, "讀層紀錄：前 52 個位元組是標頭", "lbl")
    rows = [["標頭"] * 8, ["標頭"] * 4 + ["0", "1", "2", "3"], [str(4 + i) for i in range(8)]]
    f.grid(560, 40, rows, cw=46, ch=36, names=["第 5 筆", "第 6 筆", "第 7 筆"], name_w=70, dim={(0, i) for i in range(8)} | {(1, i) for i in range(4)},
           ok={(1, i) for i in range(4, 8)} | {(2, i) for i in range(8)})
    f.text(560, 186, "數字是 WBUF 的位址。標頭照樣搬、照樣花週期，只是不存。", "sm")
    f.box(20, 214, 1000, 92, ("lbl", "最後一筆怎麼判斷"), ("sm", "at 是已經搬了幾個位元組（0、8、16…）。這一筆搬完就夠了，也就是 at ＋ 8 ≥ 總長度，而且這個週期真的有 ack。"),
          ("sm", "寫成 at ＋ 8 > 總長度，剛好是 8 的倍數時會多搬一筆；只數整筆的，不滿 8 個的那一筆就丟了（第 7 節的突變）。"), kind="npu")
    return f


def lane():
    f = Fig(360, "一條通道的內容。每個週期看窗口的一格：如果在圖裡，就更新目前最大與目前總和。N 條通道共用一個計數器，數圖裡有幾格。走到最後一格的同一個週期，"
                 "選最大或平均，夾在活化範圍裡，寫進 OBUF")
    f.box(20, 60, 150, 70, ("lbl", "這一格的 x"), ("sm", "從 IBUF 來"), kind="npu", center=True)
    f.box(260, 20, 200, 66, ("lbl", "目前最大"), ("sm", "x 比較大就換"), kind="npu", center=True)
    f.box(260, 106, 200, 66, ("lbl", "目前總和"), ("sm", "加上 x"), kind="npu", center=True)
    f.box(260, 200, 200, 66, ("lbl", "圖裡有幾格"), ("sm", "8 條通道共用一個"), kind="npu", center=True)
    f.box(560, 106, 190, 66, ("lbl", "補半個除數，再除"), ("sm", "只有平均用"), kind="npu", center=True)
    f.box(850, 60, 170, 70, ("lbl", "選一個、夾值"), ("sm", "最後一格才寫出去"), kind="npu", center=True)
    f.arrow((170, 85), (215, 85), (215, 53), (258, 53)).arrow((170, 105), (215, 105), (215, 139), (258, 139))
    f.arrow((460, 36), (935, 36), (935, 58)).arrow((460, 139), (558, 139)).arrow((460, 233), (655, 233), (655, 174))
    f.arrow((750, 139), (800, 139), (800, 95), (848, 95))
    f.text(20, 296, "窗口有幾格就花幾個週期，圖外的也算（規格第 5 節）；圖外的只是不更新。", "sm")
    f.text(20, 320, "8 條通道一次處理 8 個相鄰的通道，所以是 OH × OW × FH × FW × ceil(C ÷ 8) 個週期。", "sm")
    f.text(20, 344, "除法和最後一格在同一個週期做完：玩具架構的簡化。真的晶片用查表乘倒數，或多花幾個週期。", "sm")
    return f


def average():
    f = Fig(300, "平均池化的兩個陷阱。左邊：總和 2、除以 4 是 0.5，規格要往離 0 遠的方向進位，得 1；負 2 除以 4 得負 1。做法是先補半個除數再向 0 截斷。"
                 "右邊：3 乘 3 same 的角落，9 格裡只有 4 格在圖裡，要除以 4")
    f.text(20, 26, "進位：先往離 0 遠的方向補半個除數", "lbl")
    rows = [["2 ÷ 4", "0.5", "(2 + 2) ÷ 4", "1"], ["−2 ÷ 4", "−0.5", "(−2 − 2) ÷ 4", "−1"], ["−6 ÷ 4", "−1.5", "(−6 − 2) ÷ 4", "−2"], ["1 ÷ 4", "0.25", "(1 + 2) ÷ 4", "0"]]
    f.grid(20, 40, rows, cw=120, ch=36, cols=["要算的", "真正的值", "實際做的", "結果"], hot={(i, 3) for i in range(4)})
    f.text(20, 250, "除法本身向 0 截斷，和 C++ 的 / 一樣。", "sm")
    f.text(560, 26, "角落的窗口：圖外的不算", "lbl")
    f.grid(560, 40, [["圖外", "圖外", "圖外"], ["圖外", "−90", "−90"], ["圖外", "−90", "−90"]], cw=80, ch=44,
           dim={(0, 0), (0, 1), (0, 2), (1, 0), (2, 0)}, hot={(1, 1), (1, 2), (2, 1), (2, 2)})
    f.text(560, 212, "−360 ÷ 4 = −90", "ok").text(700, 212, "−360 ÷ 9 = −40", "bad")
    f.text(560, 250, "分母是「圖裡有幾格」，不是窗口的大小。", "sm")
    return f


def layers():
    f = Fig(400, "小 CNN 每一層的週期拆成等待、搬運、計算。" + "；".join(
        f"第 {i} 層 {n} 共 {t}，計算 {c}、搬運 {b}、等待 {WAIT}" for i, ((n, c, _), b, t) in enumerate(zip(LAYERS, BEATS, TOTAL))) + "。合計 2453")
    f.text(20, 26, "一張影像：2453 個週期花在哪裡", "lbl")
    sx, x0 = 0.86, 190
    for i, ((n, c, _), b, t) in enumerate(zip(LAYERS, BEATS, TOTAL)):
        y = 46 + i * 40
        f.text(20, y + 19, f"{i}　{n}", "mono")
        x = x0
        for v, col in ((WAIT, "var(--c-tool)"), (b, "var(--c-model)"), (c, "var(--c-npu)")):
            rect(f, x, y, v * sx - 2, 28, col)
            x += v * sx
        f.text(x + 8, y + 19, str(t), "mono")
    for i, (s, v, col) in enumerate((("等待", WAIT * 7, "var(--c-tool)"), ("搬運", sum(BEATS), "var(--c-model)"), ("計算", sum(c for _, c, _ in LAYERS), "var(--c-npu)"))):
        rect(f, 190 + i * 200, 342, 18, 18, col)
        f.text(216 + i * 200, 356, f"{s} {v}", "sm")
    f.text(20, 388, "這張表在第 14 章是用公式算的，第 15 章是 C++ 模型數出來的，現在是電路自己走出來的：三個來源，同一個數字。", "sm")
    return f
