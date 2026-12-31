"""第 49 章的圖（驅動的記憶體與中斷）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def two_addresses():
    f = Fig(320, "同一塊 256 KiB 的實體記憶體有兩個位址：核心經分頁表用虛擬位址 npu->buf，NPU 直接用實體位址 npu->buf_dma；dma_alloc_coherent 一次給兩個")
    f.box(20, 50, 260, 90, ("lbl", "驅動（CPU）"), ("mono", "npu->buf"), ("sm", "0xffff… 開頭的虛擬位址"), kind="model", center=True)
    f.box(20, 180, 260, 90, ("lbl", "NPU"), ("mono", "npu->buf_dma"), ("sm", "0x80d80000，寫進暫存器"), kind="guest", center=True)
    f.box(340, 65, 150, 60, ("sm", "分頁表"), kind="guest", center=True)
    f.arrow((282, 95), (338, 95)).arrow((492, 95), (638, 130)).arrow((282, 225), (638, 190))
    f.text(440, 245, "沒有分頁表，直接就是實體位址", "sm", "middle")
    f.text(780, 40, "RAM", "lbl", "middle")
    rect(f, 640, 52, 280, 60, "var(--muted)", 0.08)
    for x, w, t, c in ((640, 90, "層紀錄", K), (734, 80, "輸入", H), (818, 102, "輸出", M)):
        rect(f, x, 120, w, 80, c, 0.35)
        f.text(x + w / 2, 165, t, "sm", "middle")
    rect(f, 640, 208, 280, 60, "var(--muted)", 0.08)
    f.text(935, 165, "256 KiB", "sm")
    f.text(20, 306, "dma_alloc_coherent 一次給兩個位址。拿錯的那一個給 NPU，它會去讀寫完全不相干的地方。", "key")
    return f


def reach():
    f = Fig(270, "RAM 從 2 GiB 開始。NPU 的位址暫存器 32 位元，最多到 4 GiB；4 GiB 的記憶體有一半它搆不到，所以要先告訴核心")
    f.text(20, 28, "板子有 4 GiB 的記憶體", "lbl")
    for i, t in enumerate(("0", "2 GiB", "4 GiB", "6 GiB")):
        x = 20 + i * 320
        f.line((x, 50), (x, 116)) if i < 4 else None
        f.text(min(x, 960), 134, t, "sm", "start" if i == 0 else "middle")
    rect(f, 20, 60, 318, 44, "var(--muted)", 0.08)
    f.text(180, 87, "裝置的暫存器等", "sm", "middle")
    rect(f, 342, 60, 316, 44, M, 0.4)
    f.text(500, 87, "RAM：NPU 搆得到", "sm", "middle")
    rect(f, 662, 60, 316, 44, "var(--bad)", 0.3)
    f.text(820, 87, "RAM：NPU 搆不到", "sm", "middle")
    f.text(20, 178, "dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32))", "mono")
    f.text(480, 178, "→ 核心只從中間那一段配", "key")
    f.text(20, 212, "故意寫成 64：核心給了 0x100600000。寫進暫存器剩下 0x00600000，NPU 說「位址不對」。", "bad")
    f.text(20, 244, "整行拿掉反而沒事：平台裝置的預設就是 32 位元。還是要寫，因為那是別人的預設，不是我們的保證。", "sm")
    return f


def timeline():
    f = Fig(360, "一層的時間軸：送出的人寫 START 之後睡著，CPU 去跑別的程式；NPU 做完拉中斷線，處理函式清掉狀態、叫醒，送出的人醒來讀結果")
    lanes = ((50, "送出的人"), (130, "CPU 上的別人"), (210, "中斷處理函式"), (290, "NPU"))
    for y, t in lanes:
        f.text(20, y + 25, t, "lbl")
        f.line((160, y + 40), (1020, y + 40), dash=True)
    rect(f, 170, 50, 130, 34, M, 0.45); f.text(235, 72, "寫暫存器", "sm", "middle")
    rect(f, 304, 50, 542, 34, "var(--muted)", 0.08, True); f.text(575, 72, "睡在 done 上（不佔 CPU）", "sm", "middle")
    rect(f, 850, 50, 130, 34, M, 0.45); f.text(915, 72, "讀結果", "sm", "middle")
    rect(f, 304, 130, 366, 34, H, 0.35); f.text(487, 152, "照常執行", "sm", "middle")
    rect(f, 674, 210, 110, 34, K, 0.4); f.text(729, 232, "清掉、叫醒", "sm", "middle")
    rect(f, 290, 290, 380, 34, G, 0.4); f.text(480, 312, "BUSY", "sm", "middle")
    f.arrow((292, 86), (292, 288)); f.text(300, 270, "START", "mono")
    f.arrow((672, 288), (690, 246)); f.text(700, 278, "中斷線 → PLIC", "sm")
    f.arrow((784, 226), (860, 86)); f.text(840, 170, "complete()", "mono")
    f.text(20, 350, "處理函式打斷的是「不相干的人」，所以只能做最少的事：不能睡、不能久。", "key")
    return f


def order():
    f = Fig(300, "啟動之前要先把 done 歸零。順序反過來，或忘了清中斷狀態，就會有一次多出來的完成：下一層還沒做，就以為做完了，讀到上一層的結果")
    f.text(20, 28, "對：每一層剛好一次「完成」", "ok").text(20, 160, "錯：處理函式忘了清 STATUS", "bad")
    for i in range(3):
        x = 20 + i * 330
        for y, ok in ((44, True), (176, False)):
            rect(f, x, y, 60, 34, K, 0.3); f.text(x + 30, y + 22, "歸零", "sm", "middle")
            rect(f, x + 66, y, 60, 34, M, 0.45); f.text(x + 96, y + 22, f"第 {i} 層", "sm", "middle")
            bad = not ok and i > 0
            rect(f, x + 132, y, 80 if not bad else 16, 34, G, 0.3)
            if not bad:
                f.text(x + 172, y + 22, "等", "sm", "middle")
            rx = x + (218 if not bad else 154)
            rect(f, rx, y, 90, 34, "var(--ok)" if not bad else "var(--bad)", 0.35)
            f.text(rx + 45, y + 22, f"讀到第 {i} 層" if not bad else f"讀到第 {i - 1} 層", "sm", "middle")
    f.text(20, 112, "第 0 層：388 週期　　第 1 層：201 週期　　第 2 層：848 週期", "mono")
    f.text(20, 244, "中斷線一直拉著：剛歸零，處理函式又被叫一次，complete() 就多了一次。", "sm")
    f.text(20, 270, "實測印出：layer 1: 388 cycles, expected 201。整串結果往後錯一格，7 層只對 1 層。", "bad")
    f.text(20, 294, "規矩和第 18、38 章相同：先清掉，再叫醒；啟動之前先歸零。", "key")
    return f


def giveup():
    f = Fig(300, "NPU 不回應時：等到時限，讀狀態、印出來，SOFT_RESET 讓它停下來，再等可能正在執行的中斷處理做完，回傳 -ETIMEDOUT")
    steps = (("等 10 秒", "沒有中斷"), ("印出 STATUS", "0x1：還在 BUSY"), ("SOFT_RESET", "停下來，不再寫記憶體"), ("synchronize_irq", "等別的 CPU 處理完"), ("-ETIMEDOUT", "只有這一層失敗"))
    for i, (a, b) in enumerate(steps):
        x = 20 + i * 204
        f.box(x, 50, 180, 70, ("lbl", a), ("sm", b), kind="model" if i in (2, 3) else "", center=True)
        if i < 4:
            f.arrow((x + 182, 85), (x + 202, 85))
    f.text(518, 146, "少了這一步", "bad", "middle").text(722, 146, "少了這一步", "bad", "middle")
    f.text(518, 168, "NPU 之後還會寫進緩衝區", "sm", "middle").text(722, 168, "遲到的中斷會算在下一層頭上", "sm", "middle")
    f.text(20, 232, "時限怎麼定：規格允許的最慢一層是 2^28 次比較，一個週期比一次，100 MHz 要 2.7 秒。時限一定要比它長。", "key")
    f.text(20, 260, "QEMU 要「真的去算」，那段時間 CPU 停在寫 START 的那一行，時鐘照走，所以再留一些。", "sm")
    f.text(20, 284, "真的 NPU 不會讓 CPU 停住。", "sm")
    return f


def atomic():
    f = Fig(260, "在中斷處理函式裡睡覺：這時候沒有人可以換，核心的除錯檢查會說 scheduling while atomic")
    rect(f, 20, 50, 300, 44, H, 0.35); f.text(170, 77, "某一支程式正在執行", "sm", "middle")
    rect(f, 324, 50, 200, 44, K, 0.4); f.text(424, 77, "中斷處理函式", "sm", "middle")
    rect(f, 528, 50, 220, 44, H, 0.35); f.text(638, 77, "剛才那一支繼續", "sm", "middle")
    f.text(20, 34, "借用別人的堆疊與時間，做完要馬上還", "lbl")
    f.arrow((424, 96), (424, 140))
    f.text(436, 126, "在這裡睡覺？要換誰上來？被打斷的那一支還沒存好。", "bad")
    f.box(20, 146, 880, 40, ("mono", "BUG: scheduling while atomic: ksoftirqd/0/10/0x00010000 …　bitexact_npu_irq at npu_hw.c:57"), stroke="key")
    f.text(20, 220, "平常的核心：同一份錯的驅動，答案照樣全對。只有會抓錯的那一份說話。", "key")
    f.text(20, 246, "同樣不能在這裡做的：kmalloc(GFP_KERNEL)、拿 mutex、從一般程式複製資料。它們都可能睡。", "sm")
    return f
