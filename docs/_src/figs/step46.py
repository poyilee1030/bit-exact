"""第 46 章的圖（DMA、時間與中斷）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def vline(f, x, y0, y1, color="var(--muted)", dash=True):
    f.raw(f'<path d="M{x:.1f} {y0} V{y1}" stroke="{color}" stroke-width="1.6"{" stroke-dasharray=%s4 3%s" % (chr(34), chr(34)) if dash else ""}/>')


def timeline():
    f = Fig(350, "寫 START 的那一刻，模型就把輸入讀完、算完了；外殼排一個定時器，388 個週期之後才把輸出寫進 RAM、拉起中斷線。韌體在這中間只看得到 BUSY")
    a, b = 230, 800
    for y, t, s in ((60, "韌體看到的", "STATUS"), (140, "外殼", "bitexact_npu.c"), (220, "模型", "NpuDevice")):
        f.text(20, y + 14, t, "lbl").text(20, y + 32, s, "sm")
    for x in (a, b):
        vline(f, x, 40, 268)
    f.text(a, 30, "寫 START", "key", "middle").text(b, 30, "第 388 個週期（3880 奈秒後）", "key", "middle")
    rect(f, a, 60, b - a, 38, H, 0.25)
    f.text((a + b) / 2, 84, "BUSY = 1", "mono", "middle")
    rect(f, b, 60, 210, 38, "var(--ok)", 0.3)
    f.text(b + 105, 84, "DONE = 1、中斷", "mono", "middle")
    rect(f, a, 140, b - a, 38, M, 0.12, True)
    f.text((a + b) / 2, 164, "定時器在等。這段時間外殼與模型什麼都不做", "sm", "middle")
    rect(f, a, 220, 120, 38, M, 0.5)
    f.text(a + 60, 244, "讀輸入、算完", "lbl", "middle")
    rect(f, b, 220, 120, 38, M, 0.5)
    f.text(b + 60, 244, "寫輸出", "lbl", "middle")
    f.text((a + 120 + b) / 2, 244, "答案已經有了，但是不說", "sm", "middle")
    f.text(20, 304, "BUSY 的時候韌體不可以碰輸入與輸出（規格第 10 節），所以它分不出來「慢慢算」和「早就算完、晚點說」。", "key")
    f.text(20, 330, "電腦上真的花掉的時間和這 3880 奈秒無關：那是板子裡的時鐘。", "sm")
    return f


def dma():
    f = Fig(300, "NPU 讀寫 RAM 的路：模型叫外殼給它的函式，外殼走 QEMU 的系統位址空間。落在 RAM 就搬，落在 tohost 這種裝置上會被拒絕，模型回報 ERR_ADDR")
    f.box(20, 90, 200, 70, ("lbl", "模型"), ("sm", "要讀 0x8002_0000"), kind="model", center=True)
    f.box(290, 90, 200, 70, ("mono", "npu_dma()"), ("sm", "外殼給的函式指標"), kind="model", center=True)
    f.box(560, 20, 170, 210, ("lbl", "系統的位址空間"), ("sm", "核心也走這裡"), kind="guest", center=True)
    f.arrow((222, 125), (288, 125)).arrow((492, 125), (558, 125))
    f.box(810, 20, 210, 60, ("lbl", "RAM"), ("sm", "回傳 0：搬好了"), stroke="ok", center=True)
    f.box(810, 95, 210, 60, ("lbl", "tohost"), ("sm", "不收 1 個位元組：拒絕"), stroke="bad", center=True)
    f.box(810, 170, 210, 60, ("lbl", "空的地方"), ("sm", "模型自己先擋下"), stroke="bad", center=True)
    f.arrow((732, 50), (808, 50)).arrow((732, 125), (808, 125)).arrow((732, 200), (808, 200))
    f.text(20, 264, "拒絕會變成函式的回傳值 1，模型再變成 ERR_ADDR，最後韌體從 ERR_CODE 讀到 5。", "key")
    f.text(20, 288, "少了「看回傳值」這一步，六支韌體照樣全過：它們從來不給錯的位址。", "sm")
    return f


def timer():
    f = Fig(400, "定時器的三條規則，各有一種寫錯的方法：忙的時候又寫暫存器不能重排；重設要取消，不然舊的定時器會讓下一層提早做完")
    x0, u = 250, 3.2
    f.text(20, 24, "一層要 100 個週期", "sm")
    for i in range(0, 201, 50):
        f.text(x0 + i * u, 24, str(i), "sm", "middle")

    def row(y, title, note, bars, ok, says):
        f.text(20, y + 14, title, "lbl").text(20, y + 32, note, "sm")
        for s, e, c, o, d in bars:
            rect(f, x0 + s * u, y, (e - s) * u, 26, c, o, d)
            vline(f, x0 + e * u, y - 5, y + 31, "var(--ok)" if ok else "var(--bad)", False)
        f.text(x0 + 206 * u, y + 18, says, "ok" if ok else "bad")
    row(50, "一般", "", [(0, 100, M, .4, False)], True, "100 做完")
    row(110, "50 時又寫 START", "排好的不重排", [(0, 100, M, .4, False)], True, "100 做完")
    row(156, "", "✗ 每次都重排", [(0, 150, M, .4, False)], False, "150 才做完")
    row(216, "50 重設、馬上再做", "取消舊的，再排新的", [(0, 50, M, .15, True), (50, 150, M, .4, False)], True, "150 做完")
    row(262, "", "✗ 忘了取消", [(0, 50, M, .15, True), (50, 100, M, .4, False)], False, "100 就做完")
    vline(f, x0 + 50 * u, 104, 296, K)
    f.text(20, 336, "忘了取消、又沒有馬上做下一層的話，看不出錯：時間到了，模型手上沒有工作，什麼事都沒有。", "key")
    f.text(20, 362, "只檢查「重設之後沒有遲到的中斷」的那一項測試，抓不到這個錯。", "sm")
    f.text(20, 386, "要「重設後馬上再做一層」，舊的定時器才會被看見。", "sm")
    return f


def answers():
    f = Fig(330, "只和模擬器比抓不到模型的錯，因為兩邊是同一份程式；和 NumPy 比才抓得到。外殼的錯兩種都抓得到")
    f.box(20, 40, 210, 60, ("lbl", "模擬器"), ("sm", "NpuDevice"), kind="model", center=True)
    f.box(20, 130, 210, 60, ("lbl", "QEMU"), ("sm", "外殼＋同一份 NpuDevice"), kind="model", center=True)
    f.box(20, 220, 210, 60, ("lbl", "NumPy"), ("sm", "另外照規格寫的"), kind="host", center=True)
    f.raw('<path d="M125 102 V128 M125 192 V218" stroke="var(--muted)" stroke-width="2"/>')
    f.text(140, 120, "比", "sm").text(140, 210, "比", "sm")
    f.text(520, 28, "只和模擬器比", "lbl", "middle").text(850, 28, "和 NumPy 比", "lbl", "middle")
    rows = (("模型的捨入改錯一處", ("四支都相同：看不出來", "bad"), ("第 2 層的檢查碼不同", "ok")),
            ("外殼忘了把輸出寫進 RAM", ("不同", "ok"), ("不同", "ok")),
            ("DMA 的位址差 1", ("不同", "ok"), ("不同", "ok")))
    for i, (t, a, b) in enumerate(rows):
        y = 44 + i * 74
        f.text(380, y + 6, t, "sm", "start")
        f.box(380, y + 14, 290, 38, (a[1], a[0]), stroke=a[1], center=True)
        f.box(710, y + 14, 290, 38, (b[1], b[0]), stroke=b[1], center=True)
    f.text(20, 316, "這是真的試出來的：改錯捨入之後，「和模擬器相同」的 4 項全部是綠的，「和 NumPy 相同」的 4 項全部是紅的。", "key")
    return f


def nanosecond():
    f = Fig(320, "一層的檢查：時鐘撥到做完前 1 奈秒，還是 BUSY、輸出區沒有被動過；再撥 1 奈秒，DONE、輸出和 NumPy 相同、前後的保護區沒有被動過")
    x, w = 40, 380
    for k, (x, t, st, cls) in enumerate(((40, "撥 10 × T − 1 奈秒", "STATUS = BUSY、中斷線 0", "sm"), (600, "再撥 1 奈秒", "STATUS = DONE、中斷線 1", "ok"))):
        f.text(x, 30, t, "lbl").text(x, 54, st, cls)
        for i in range(10):
            guard = i in (0, 1, 8, 9)
            new = k == 1 and not guard
            rect(f, x + i * 38, 76, 34, 40, G if guard else ("var(--ok)" if new else "var(--muted)"), 0.35 if new or guard else 0.15)
            f.text(x + i * 38 + 17, 101, "A5" if not new else ("12", "F0", "07", "80", "3C", "5E")[i - 2], "mono", "middle")
        f.text(x + 34, 138, "保護區", "sm", "middle").text(x + 190, 138, "輸出區", "sm", "middle").text(x + 338, 138, "保護區", "sm", "middle")
    f.arrow((440, 96), (580, 96))
    f.text(510, 86, "時鐘由測試撥", "sm", "middle")
    f.text(40, 186, "先把整塊填成 0xA5，再啟動。", "sm")
    f.text(40, 212, "撥之前：輸出區還是 A5，表示沒有偷跑。", "sm")
    f.text(40, 238, "撥之後：輸出區和 NumPy 逐位元相同；保護區還是 A5，表示沒有多寫。", "sm")
    f.text(40, 280, "1000 層都這樣檢查，加起來 1 秒多：不跑 RISC-V 指令，時鐘也不用真的等。", "key")
    return f


def icount():
    f = Fig(330, "輪詢版多 300 條的原因：第 T 條指令剛好在讀 STATUS 時，模擬器看到 DONE，QEMU 的定時器在這條做完之後才響，所以多看一圈，一圈 3 條")
    f.text(20, 74, "模擬器", "lbl").text(20, 194, "QEMU", "lbl")
    f.text(20, 212, "-icount", "sm")
    names = ("sw START", "…", "lw STATUS", "andi", "beqz", "lw STATUS", "andi", "beqz")
    xs = [130 + i * 112 for i in range(8)]
    for y, stop in ((50, 5), (170, 8)):
        for i, n in enumerate(names):
            if i >= stop:
                continue
            rect(f, xs[i], y, 104, 38, K if "START" in n else H, 0.4 if "lw" in n or "START" in n else 0.15)
            f.text(xs[i] + 52, y + 24, n, "mono", "middle")
    f.text(xs[2] + 52, 30, "START 之後的第 T 條", "key", "middle")
    f.text(xs[2] + 52, 108, "看到 DONE", "ok", "middle")
    f.text(xs[5] + 10, 74, "離開迴圈", "sm")
    f.text(xs[2] + 52, 228, "還是 BUSY", "bad", "middle").text(xs[5] + 52, 228, "看到 DONE", "ok", "middle")
    f.arrow((xs[3] - 4, 146), (xs[3] - 4, 168))
    f.text(xs[3] - 4, 140, "定時器在這裡響", "key", "middle")
    f.text(20, 270, "平均每張影像有一層剛好這樣：100 × 3 = 300 條。", "sm")
    f.text(20, 294, "證明：暫時把定時器提早一條指令的時間，301 就變成 1。", "key")
    f.text(20, 318, "剩下的 1 條兩個版本都有：QEMU 把「清掉 minstret」的那條指令自己也算進去。中斷版沒有輪詢，所以只差這 1 條。", "sm")
    return f


def speed():
    f = Fig(300, "三個平台的速度，Release，秒。100 張推論：模擬器 0.14、TLM 1.13、QEMU 0.09。只有核心在忙的 bench-O2：0.77、6.36、0.036")
    f.text(20, 26, "100 張推論（中斷版）", "lbl").text(20, 160, "bench-O2：只有核心在忙，4800 萬條", "lbl")
    for y0, vals in ((40, (("模擬器", .143, H), ("TLM", 1.129, M), ("QEMU", .090, G))), (174, (("模擬器", .770, H), ("TLM", 6.357, M), ("QEMU", .036, G)))):
        top = max(v for _, v, _ in vals)
        for i, (n, v, c) in enumerate(vals):
            y = y0 + i * 30
            f.text(20, y + 17, n, "sm")
            rect(f, 100, y, max(3, 760 * v / top), 22, c, 0.5)
            f.text(100 + max(3, 760 * v / top) + 10, y + 17, f"{v:.3f} 秒" if v < .1 else f"{v:.2f} 秒", "mono")
    f.text(20, 290, "推論時 QEMU 只快一點：時間大半花在 NPU 的模型上，那是同一份 C++。只有指令時快 21 倍。", "key")
    return f
