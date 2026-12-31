"""第 51 章的圖（/dev/bitexact-npu）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"
OK, BAD, MUTED = "var(--ok)", "var(--bad)", "var(--muted)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def block(f, x, y, w, h, color, text, op=0.4, cls="lbl", dash=False):
    rect(f, x, y, w, h, color, op, dash)
    f.text(x + w / 2, y + h / 2 + 5, text, cls, "middle")


def calls():
    f = Fig(400, "一般程式用四個系統呼叫：open 拿到緩衝區、mmap 對應到自己的位址、ioctl RUN 送出並睡著、close 歸還。每一個在核心裡各有一個函式")
    f.text(150, 28, "一般程式", "lbl", "middle").text(610, 28, "核心：chardev.c", "lbl", "middle").text(940, 28, "NPU", "lbl", "middle")
    f.line((300, 40), (300, 372), dash=True)
    f.text(300, 392, "系統呼叫：從這裡過去，權限就不同了", "sm", "middle")
    rows = (
        ("open(\"/dev/bitexact-npu\")", "npu_open：配 256 KiB，全部是 0", None),
        ("mmap(fd, 256 KiB)", "npu_mmap：同一塊，對應到程式的位址空間", None),
        ("把層紀錄、輸入寫進去", None, None),
        ("ioctl(fd, RUN, &run)", "npu_ioctl：複製參數、檢查、排隊、睡著", "做一層"),
        ("從同一塊讀輸出", None, None),
        ("close(fd)", "npu_release：最後一個人走了才還", None),
    )
    for i, (a, b, c) in enumerate(rows):
        y = 48 + i * 54
        f.box(20, y, 260, 40, ("mono" if b else "sm", a), kind="host", center=True)
        if b:
            f.arrow((282, y + 20), (338, y + 20))
            f.box(340, y, 500, 40, ("sm", b), kind="model", center=True)
        if c:
            f.arrow((842, y + 14), (878, y + 14)).arrow((878, y + 30), (842, y + 30))
            f.box(880, y, 130, 40, ("sm", c), kind="guest", center=True)
    f.text(350, 178, "這兩步沒有經過核心：直接讀寫記憶體", "key").text(350, 286, "一次都不用複製", "key")
    return f


def one_memory():
    f = Fig(300, "同一塊緩衝區，程式、核心、NPU 各用不同的位址看它；程式只說第幾個位元組，由驅動換成 NPU 的位址")
    for i, (t, a, k) in enumerate((("程式", "buf = 0x3f8c…", "host"), ("核心", "0xffff… 開頭", "model"), ("NPU", "0x83700000", "guest"))):
        f.box(20, 40 + i * 74, 250, 56, ("lbl", t), ("mono", a), kind=k, center=True)
        f.arrow((272, 68 + i * 74), (398, 120 + i * 22))
    rect(f, 400, 96, 620, 80, MUTED, 0.08)
    block(f, 406, 104, 130, 64, K, "層紀錄", 0.35)
    block(f, 552, 104, 80, 64, H, "輸入", 0.35)
    block(f, 700, 104, 180, 64, M, "輸出", 0.35)
    for x, t in ((406, "0"), (552, "256"), (700, "4096"), (1020, "262144")):
        f.text(x, 196, t, "mono", "end" if x > 1000 else "start")
    f.text(400, 82, "緩衝區 256 KiB", "lbl")
    f.text(400, 226, "程式說的是「第幾個位元組」：layer = 0、input = 256、output = 4096", "key")
    f.text(400, 250, "它說的位址對 NPU 沒有意義，也不能信；位移一比大小，就知道有沒有出界。", "sm")
    f.text(20, 286, "核心不搬資料，也不看裡面放了什麼。", "sm")
    return f


def owners():
    f = Fig(310, "每開一次檔案就有自己的緩衝區；close 之後，只要 mmap 的對應還在，核心就不會叫 release，緩衝區也不會給別人")
    f.text(20, 28, "程式 A", "lbl")
    marks = ((20, 120, "open", H), (144, 120, "mmap", H), (268, 220, "用", H), (492, 120, "close", H), (616, 200, "還能讀寫", H), (820, 120, "munmap", H))
    for x, w, t, c in marks:
        block(f, x, 40, w, 36, c, t, 0.35)
    f.text(20, 112, "檔案有幾個人在用", "lbl")
    for x, w, t in ((20, 120, "1"), (144, 344, "2：fd 與對應"), (492, 324, "1：只剩對應"), (820, 200, "0")):
        block(f, x, 122, w, 30, MUTED, t, 0.12)
    f.arrow((880, 156), (880, 186))
    f.box(740, 188, 280, 50, ("lbl", "npu_release"), ("sm", "這時候才歸還緩衝區"), kind="model", center=True)
    f.text(20, 190, "程式 B", "lbl")
    block(f, 20, 202, 120, 36, G, "open", 0.35)
    f.text(152, 225, "拿到的一定是另一塊，而且全部是 0", "sm")
    f.text(20, 274, "核心替每個開著的檔案數人頭。所以驅動只要在 release 還，就不會還太早，也不會忘了還。", "key")
    f.text(20, 298, "程式當掉、被殺掉時，核心會替它關檔、拿掉對應，走的是同一條路。", "sm")
    return f


def layout():
    f = Fig(290, "RUN 的參數是 64 個位元組、16 個 32 位元的整數：前八個程式填，中間五個驅動填，最後三個保留；公布之後不能改")
    names = ("layer", "input", "output", "in_h", "in_w", "in_c", "in_zp", "flags", "error", "out_h", "out_w", "out_c", "cycles", "0", "0", "0")
    for i, n in enumerate(names):
        x, y = 20 + (i % 8) * 125, 56 + (i // 8) * 74
        c = H if i < 7 else MUTED if n in ("flags", "0") else M
        block(f, x, y, 121, 44, c, n, 0.35 if c != MUTED else 0.1)
        f.text(x, y - 6, str(4 * i), "sm")
    f.text(20, 28, "程式填", "lbl").text(110, 28, "→ 位移、形狀", "sm")
    f.text(300, 28, "驅動填", "key").text(390, 28, "→ 結果", "sm").text(560, 28, "保留", "lbl").text(630, 28, "→ 現在一定要是 0", "sm")
    f.text(20, 214, "為什麼保留的一定要檢查是 0：現在放行亂七八糟的值，以後想給它意思時，舊程式就壞了。", "key")
    f.text(20, 240, "為什麼全部是 32 位元：long 與指標在 32、64 位元的程式裡大小不同，中間還會多出對齊用的空隙。", "sm")
    f.text(20, 266, "ioctl 的號碼裡藏著結構的大小（64）：大小不同，號碼就不同，核心直接說「不認得」。", "sm")
    return f


def two_errors():
    f = Fig(350, "兩道關卡：驅動擋掉寫進暫存器就會變成別的意思的參數，回傳 errno；其餘交給 NPU 自己判斷，ioctl 成功、錯誤碼放在 error")
    f.box(20, 60, 180, 70, ("lbl", "程式的參數"), ("sm", "任何數字都可能"), kind="host", center=True)
    f.box(320, 60, 240, 70, ("lbl", "驅動"), ("sm", "寫得進暫存器嗎？"), kind="model", center=True)
    f.box(700, 60, 240, 70, ("lbl", "NPU"), ("sm", "層紀錄、形狀、範圍對嗎？"), kind="guest", center=True)
    f.arrow((202, 95), (318, 95)).arrow((562, 95), (698, 95)).arrow((440, 132), (440, 170)).arrow((820, 132), (820, 170))
    f.box(300, 172, 280, 60, ("lbl", "ioctl 回傳 -1"), ("mono", "errno = EINVAL"), stroke="bad", center=True)
    f.box(680, 172, 280, 60, ("lbl", "ioctl 回傳 0"), ("mono", "run.error = 5"), stroke="key", center=True)
    f.text(440, 258, "in_h = 2056 → 只剩 11 個位元 → 8", "mono", "middle")
    f.text(440, 280, "不擋的話，會算成另一層，還說成功", "bad", "middle")
    f.text(820, 258, "輸出超出緩衝區、種類不認得", "sm", "middle")
    f.text(820, 280, "它自己說得清楚，不用再寫一份規則", "ok", "middle")
    f.text(20, 324, "所以要看兩個地方：先看 ioctl 有沒有成功，再看 error。只看一個，就會把「做錯了」當成「做完了」。", "key")
    return f


def queue():
    f = Fig(290, "NPU 一次只能做一層：程式 A 拿著鎖睡著等中斷，程式 B 在鎖外面睡著排隊，A 做完放開，B 才寫暫存器")
    for y, t in ((50, "程式 A"), (110, "程式 B"), (170, "NPU")):
        f.text(20, y + 23, t, "lbl")
    block(f, 110, 50, 90, 34, M, "寫暫存器", 0.45); block(f, 204, 50, 250, 34, MUTED, "睡著等 NPU（拿著鎖）", 0.1, "sm"); block(f, 458, 50, 90, 34, M, "讀結果", 0.45)
    block(f, 160, 110, 390, 34, MUTED, "睡著等鎖", 0.1, "sm"); block(f, 554, 110, 90, 34, M, "寫暫存器", 0.45); block(f, 648, 110, 250, 34, MUTED, "睡著等 NPU（拿著鎖）", 0.1, "sm")
    block(f, 204, 170, 250, 34, G, "A 的層"); block(f, 648, 170, 250, 34, G, "B 的層")
    f.arrow((548, 84), (566, 108)); f.text(580, 100, "放開鎖", "sm")
    f.text(20, 240, "拿掉鎖：B 改掉 A 剛寫好的暫存器，兩邊各 1000 層，答案就錯了。測試真的這樣試過。", "bad")
    f.text(20, 268, "現在是「誰搶到算誰的」。先來先做、等到一半被殺掉怎麼辦，是第 53 步的事。", "sm")
    return f


def private():
    f = Fig(250, "用 MAP_PRIVATE 對應時，第一次寫入核心會複製一頁給程式，之後程式寫的都在自己那一份，NPU 看到的還是原來的")
    f.box(20, 60, 200, 60, ("lbl", "程式"), ("sm", "MAP_PRIVATE"), kind="host", center=True)
    f.box(400, 40, 280, 50, ("lbl", "自己的一份"), ("sm", "第一次寫入時複製出來的"), stroke="bad", center=True)
    f.box(400, 120, 280, 50, ("lbl", "緩衝區"), ("sm", "還是全部 0"), kind="model", center=True)
    f.box(800, 120, 200, 50, ("lbl", "NPU"), kind="guest", center=True)
    f.arrow((222, 82), (398, 66)).arrow((798, 145), (682, 145))
    f.text(310, 58, "寫", "sm", "middle").text(740, 136, "讀", "sm", "middle")
    f.text(20, 206, "程式以為放好了，NPU 卻說「種類不認得」。這種錯很難找，所以驅動直接拒絕：EINVAL。", "key")
    f.text(20, 232, "平常 fork 之後，父子兩邊各改各的，靠的就是同一個機制。", "sm")
    return f
