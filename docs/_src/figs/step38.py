"""第 38 章的圖（FreeRTOS 上的 NPU 推論）。"""
from svgkit import Fig

I, P, B, N, K = "var(--c-model)", "var(--ok)", "var(--c-host)", "var(--c-guest)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="3" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def tasks():
    f = Fig(310, "三個工作：推論優先權最高，啟動 NPU 之後睡著，由中斷叫醒；答案經佇列交給印結果的工作；背景計算優先權最低，拿剩下的時間")
    f.box(20, 60, 260, 70, ("lbl", "推論（優先權 3）"), ("sm", "一層一層啟動 NPU，算檢查碼"), stroke="c-model", center=True)
    f.box(420, 60, 200, 70, ("lbl", "佇列"), ("sm", "第幾張、答案"), center=True)
    f.box(760, 60, 260, 70, ("lbl", "印結果（優先權 2）"), ("sm", "收齊 100 張再印"), stroke="ok", center=True)
    f.arrow((282, 95), (418, 95)).arrow((622, 95), (758, 95))
    f.box(20, 200, 260, 60, ("lbl", "NPU"), stroke="c-guest", center=True)
    f.arrow((90, 132), (90, 198)).text(80, 170, "START", "mono", "end")
    f.arrow((210, 198), (210, 132)).text(222, 170, "中斷 → 號誌（semaphore）", "key")
    f.box(760, 200, 260, 60, ("lbl", "背景（優先權 1）"), ("sm", "算質數，沒有盡頭"), stroke="c-host", center=True)
    f.text(420, 236, "沒有人要跑的時候才輪到它 →", "sm")
    f.text(20, 296, "號誌就是一個「好了沒」的旗標，加上「誰在等它」。等的人在睡，不用自己去看。", "key")
    return f


def layer():
    f = Fig(300, "最長的一層，NPU 算 848 個週期：推論去睡、換到別人花 472 步，別人得到 376 步，做完之後叫醒推論花 323 步")
    x0, k = 120, 900 / 1171
    f.text(20, 71, "核心", "lbl").text(20, 131, "NPU", "lbl")
    for a, b, s, c, op in ((0, 472, "推論去睡、換人：472", I, 0.35), (472, 848, "別的工作：376", B, 0.5), (848, 1171, "中斷、換回來：323", I, 0.35)):
        rect(f, x0 + a * k, 46, (b - a) * k - 3, 40, c, op)
        f.text(x0 + (a + b) / 2 * k, 71, s, "lbl", "middle")
    rect(f, x0, 106, 848 * k - 3, 40, N, 0.45)
    f.text(x0 + 424 * k, 131, "算 848 個週期", "lbl", "middle")
    f.raw(f'<path d="M{x0 + 848 * k:.1f} 34 V160" stroke="var(--key)" stroke-dasharray="4 3"/>')
    f.text(x0 + 848 * k, 26, "做完，拉中斷", "key", "middle")
    f.text(20, 200, "換手不是免費的：來回 795 條指令。", "lbl")
    f.text(20, 230, "472 比第 37 章的一次換手（154）多：先花 301 步發現號誌還沒來、把自己掛上等待名單，才執行 ecall。", "sm")
    f.text(20, 262, "NPU 要算超過 472 個週期，別人才拿得到時間。", "key")
    return f


def threshold():
    f = Fig(350, "七層裡只有兩層比換手的 472 步長。短的層，還沒換到別人，NPU 就做完了")
    cyc = (388, 201, 848, 101, 255, 129, 531)
    names = ("0 卷積", "1 池化", "2 depthwise", "3 ReLU", "4 卷積", "5 池化", "6 全連接")
    x0, k = 150, 0.86
    for i, (c, name) in enumerate(zip(cyc, names)):
        y = 34 + i * 36
        f.text(20, y + 18, f"第 {name}", "sm")
        rect(f, x0, y, min(c, 472) * k, 26, N, 0.35)
        if c > 472:
            rect(f, x0 + 472 * k, y, (c - 472) * k, 26, B, 0.6)
            f.text(x0 + c * k + 60, y + 18, f"給別人 {c - 472}", "ok")
        f.text(x0 + c * k + 8, y + 18, str(c), "mono")
    f.raw(f'<path d="M{x0 + 472 * k:.1f} 26 V290" stroke="var(--key)" stroke-dasharray="4 3"/>')
    f.text(x0 + 472 * k, 18, "換手要 472", "key", "middle")
    f.text(20, 320, "一張影像 NPU 算 2453 個週期，能給別人的只有 435 步。每一層要算的愈多，這個比例才會變好。", "lbl")
    return f


def isr():
    f = Fig(290, "中斷叫醒推論之後，要不要立刻換過去：有 portYIELD_FROM_ISR 就馬上換；沒有的話要等到下一個 tick，最多 10000 步")
    f.text(20, 26, "有 portYIELD_FROM_ISR", "ok")
    for x, w, s, c in ((20, 300, "背景", B), (324, 90, "中斷", N), (418, 500, "推論：馬上接著跑", I)):
        rect(f, x, 38, w, 40, c, 0.45)
        f.text(x + w / 2, 63, s, "lbl", "middle")
    f.text(20, 126, "忘了寫", "bad")
    for x, w, s, c in ((20, 300, "背景", B), (324, 90, "中斷", N), (418, 330, "回到背景", B), (752, 166, "推論", I)):
        rect(f, x, 138, w, 40, c, 0.45)
        f.text(x + w / 2, 163, s, "lbl", "middle")
    f.raw('<path d="M750 122 V194" stroke="var(--key)" stroke-dasharray="4 3"/>')
    f.text(750, 212, "下一個 tick：最多晚 10000 步", "key", "middle")
    f.text(20, 250, "兩種都對，只是第二種慢得多。程式不會錯，所以很難發現。", "sm")
    f.text(20, 276, "中斷裡只能用 FromISR 的版本：一般的版本等不到會去睡，而中斷不是工作，沒辦法睡。", "key")
    return f


def total():
    f = Fig(260, "三種等法的總步數：輪詢最少，FreeRTOS 最多，因為這個 NPU 每層只算幾百個週期")
    rows = (("輪詢", 7896698, "一直查，什麼都不做", "ok"), ("中斷＋wfi", 7934434, "24 萬步核心停著（省電）", "sm"), ("FreeRTOS", 8465844, "多 7 %；別人只拿到 4.4 萬步", "bad"))
    for i, (n, v, note, cls) in enumerate(rows):
        y = 24 + i * 56
        f.text(20, y + 25, n, "lbl")
        w = v / 8465844 * 480
        rect(f, 140, y, w, 38, N, 0.4)
        f.text(150, y + 24, f"{v} 步", "lbl")
        f.text(140 + w + 14, y + 24, note, cls)
    f.text(20, 216, "用 RTOS 不是為了讓這一件事變快，是為了讓幾件事各寫各的，還能準時。", "key")
    f.text(20, 244, "要兩者兼得：短的層用輪詢，長的層才去睡。", "sm")
    return f
