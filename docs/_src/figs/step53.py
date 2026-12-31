"""第 53 章的圖（很多程式同時用、出事的時候）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"
OK, BAD, MUTED = "var(--ok)", "var(--bad)", "var(--muted)"

# 四顆 CPU、8 支程式各 700 層：等的時候別人做完了幾層（docs/baseline.md 的 Step 53）
FIFO = {0: 2, 1: 1, 2: 1, 3: 1, 4: 1, 5: 1, 6: 9, 7: 5584}
MUTEX = {0: 2856, 1: 33, 2: 1, 3: 1, 4: 2, 5: 3, 6: 10, 7: 2, 8: 3, 9: 14, 10: 39, 11: 18, 12: 119, 13: 362, 14: 1156, 15: 674, 16: 184, 17: 48, 18: 34, 19: 9, 20: 3}


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def block(f, x, y, w, h, color, text, op=0.4, cls="lbl", dash=False):
    rect(f, x, y, w, h, color, op, dash)
    f.text(x + w / 2, y + h / 2 + 5, text, cls, "middle")


def fair():
    f = Fig(400, "等的時候別人做完幾層的分佈：用核心的 mutex 時，一半的人一排就輪到，另外近四成要等 14 層以上；自己排隊之後，幾乎每一個人都剛好等 7 層")
    for y0, title, data, c in ((160, "第 51 章：用核心的 mutex", MUTEX, BAD), (330, "現在：先來先做的隊伍", FIFO, OK)):
        f.text(20, y0 - 122, title, "lbl")
        f.line((60, y0), (980, y0))
        for k in range(21):
            n = data.get(k, 0)
            h = n / 5600 * 110
            if n:
                rect(f, 64 + k * 43, y0 - max(h, 1), 34, max(h, 1), c, 0.5)
            f.text(81 + k * 43, y0 + 18, str(k), "sm", "middle")
    f.text(125, 88, "2856 層：插隊", "bad").text(660, 118, "其他人等到 14、15 層以後", "bad")
    f.text(420, 234, "5584 層：前面剛好 7 支，各做一層", "ok")
    f.text(20, 376, "橫軸：我等的時候，別人做完了幾層。四顆 CPU、8 支程式、各 700 層，兩種都全部算對。", "sm")
    f.text(20, 396, "剛放開鎖的那一支還在 CPU 上，馬上又搶到；被叫醒的還在路上。兩種平均都是等 7 層左右，差別在分佈。", "key")
    return f


def line():
    f = Fig(330, "隊伍是一條串列，最前面的人才能用 NPU；三種情況都只做同一件事：離開，然後叫醒現在排在最前面的人")
    rows = (("平常", (("A", M, "正在用 NPU"), ("B", H, "睡著等 mine"), ("C", H, "睡著等 mine")), "新來的排在後面"),
            ("A 做完了", (("B", M, "被叫醒，換它"), ("C", H, "")), "A 離開 → 叫最前面的 B"),
            ("B 等到一半被殺掉", (("A", M, "正在用，多叫一次沒關係"), ("C", H, "")), "B 離開 → 叫最前面的 A"))
    for i, (t, people, note) in enumerate(rows):
        y = 34 + i * 84
        f.text(20, y + 25, t, "lbl")
        for k, (n, c, s) in enumerate(people):
            x = 200 + k * 130
            block(f, x, y, 90, 40, c, n, 0.4)
            f.text(x + 45, y + 58, s, "sm", "middle")
            if k:
                f.arrow((x - 2, y + 20), (x - 38, y + 20))
        f.text(640, y + 25, note, "sm")
    f.text(20, 294, "每個人帶著自己的一個 completion（mine），放在自己的堆疊上：離開隊伍之前不會回去，所以不用另外配記憶體。", "sm")
    f.text(20, 320, "三種情況走同一個函式，就少兩個寫錯的機會。", "key")
    return f


def killed():
    f = Fig(370, "程式 A 算到一半被殺掉。沒有先停 NPU 就歸還緩衝區，NPU 會把輸出寫進已經換了主人的記憶體；正確的順序是先重設 NPU，再還")
    f.text(20, 28, "錯：先還", "bad").text(20, 196, "對：先停", "ok")
    for y0, good in ((44, False), (212, True)):
        f.text(20, y0 + 22, "NPU", "sm").text(20, y0 + 68, "緩衝區", "sm")
        f.line((400, y0 - 8), (400, y0 + 96), dash=True)
        if good:
            block(f, 120, y0, 276, 34, G, "A 的層"); block(f, 404, y0, 90, 34, K, "重設")
            block(f, 120, y0 + 46, 374, 34, M, "A 的"); block(f, 498, y0 + 46, 90, 34, MUTED, "還", 0.12); block(f, 592, y0 + 46, 400, 34, H, "B 的，全部是 0")
            f.text(510, y0 + 22, "停了，不會再寫", "ok")
        else:
            block(f, 120, y0, 640, 34, G, "A 的層，沒有人叫它停"); f.arrow((760, y0 + 34), (760, y0 + 48))
            block(f, 120, y0 + 46, 276, 34, M, "A 的"); block(f, 400, y0 + 46, 90, 34, MUTED, "還", 0.12); block(f, 494, y0 + 46, 498, 34, BAD, "B 的，被寫進 A 的輸出")
    f.text(400, 156, "A 被殺掉", "sm", "middle").text(400, 324, "A 被殺掉", "sm", "middle")
    f.text(20, 356, "緩衝區的主人不只有程式：NPU 正在用的時候，它也是一個主人。最後一個主人走了才能還。", "key")
    return f


def two_cpus():
    f = Fig(330, "CPU 1 正在處理做完的中斷，CPU 0 同時放棄這一層；沒有等處理函式做完就換下一個人，遲到的完成會算在下一層頭上")
    f.text(20, 28, "沒有 synchronize_irq", "bad").text(20, 186, "有", "ok")
    for y0, good in ((44, False), (202, True)):
        f.text(20, y0 + 22, "CPU 0", "sm").text(20, y0 + 72, "CPU 1", "sm")
        block(f, 100, y0, 190, 34, M, "A 被殺掉：重設")
        block(f, 180, y0 + 50, 330, 34, K, "中斷處理：讀狀態……")
        block(f, 514, y0 + 50, 130, 34, K if good else BAD, "叫醒")
        if good:
            block(f, 294, y0, 350, 34, MUTED, "等 CPU 1 做完", 0.1, "sm")
            block(f, 648, y0, 200, 34, H, "B：歸零、啟動"); block(f, 852, y0, 150, 34, OK, "等真的做完")
        else:
            block(f, 294, y0, 200, 34, H, "B：歸零、啟動"); block(f, 498, y0, 150, 34, MUTED, "等", 0.1)
            block(f, 652, y0, 350, 34, BAD, "以為做完了，讀到還沒算好的輸出")
            f.arrow((644, y0 + 60), (664, y0 + 36))
    f.text(20, 314, "只有真的兩顆 CPU 同時跑才會發生。空隙不到一微秒，殺 1000 次也沒碰到；把處理函式放慢 100 微秒，才看得到。", "key")
    return f


def lost():
    f = Fig(240, "訊號和輪到你了同時來：B 因為訊號醒來，正要離開，A 剛好把棒子交給它；B 走的時候要再交給 C，不然 C 永遠等不到")
    for i, (a, b, c) in enumerate((("A", "做完，叫醒 B", M), ("B", "同一刻收到訊號，不等了", BAD), ("C", "還在睡", H))):
        x = 20 + i * 340
        f.box(x, 40, 280, 60, ("lbl", a), ("sm", b), kind={M: "model", H: "host"}.get(c, ""), stroke="bad" if c == BAD else None, center=True)
        if i < 2:
            f.arrow((x + 282, 70), (x + 338, 70))
    f.text(332, 30, "交棒", "sm", "middle").text(672, 30, "一定要再交一次", "key", "middle")
    f.text(20, 150, "B 只是走掉：棒子掉在地上，C 和後面的人永遠等不到。這種錯叫「遺失的喚醒」（lost wakeup）。", "bad")
    f.text(20, 178, "空隙只有幾十奈秒。把它拉長到 50 微秒：一秒之內整個系統就停住，沒有任何錯誤訊息。", "sm")
    f.text(20, 210, "所以離開隊伍只有一個函式，而且一定會叫醒最前面的人。", "key")
    return f


def phase():
    f = Fig(350, "Phase 11 與 12 做了什麼：從 QEMU 裡的一個裝置，到 Linux 驅動、介面、函式庫，八支程式同時用")
    rows = ((("53", "很多程式、出事"), ("52", "bxnpu_run、NpuSession"), H),
            (("51", "/dev/bitexact-npu"), ("49", "記憶體與中斷"), M),
            (("48", "驅動找到 NPU"), ("47", "最小的 Linux"), M),
            (("50", "DMA 視窗：規格 1.4"), ("45–46", "QEMU 裡的 NPU"), G),
            (("43–44", "自己建 QEMU、自己的板子"), ("14–17", "NPU 的規格與模型"), G))
    for i, (a, b, c) in enumerate(rows):
        y = 24 + i * 56
        for k, (n, t) in enumerate((b, a)):
            x = 20 + k * 420
            rect(f, x, y, 400, 44, c, 0.25)
            f.text(x + 16, y + 28, f"第 {n} 步", "key"); f.text(x + 130, y + 28, t, "lbl")
    for i, t in enumerate(("一般程式", "核心模組", "", "硬體的模型", "")):
        f.text(858, 52 + i * 56, t, "sm")
    f.text(20, 330, "晶片一顆都還沒有做。驅動、介面、函式庫、測試都先寫好了，還順便改了一次硬體規格。", "key")
    return f
