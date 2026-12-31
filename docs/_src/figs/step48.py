"""第 48 章的圖（第一個核心模組）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def match():
    f = Fig(350, "QEMU 產生的裝置樹裡有一個節點，compatible 是 bitexact,npu；模組帶著一張表說自己認得這個字串；核心發現兩邊相同，就呼叫模組的 probe")
    f.box(20, 40, 300, 170, ("lbl", "裝置樹（QEMU 產生）"), ("mono", "npu@10010000 {"), ("mono", '  compatible = "bitexact,npu";'),
          ("mono", "  reg = <… 0x10010000 … 0x1000>;"), ("mono", "  interrupts = <13>;"), ("mono", "};"), kind="guest")
    f.box(700, 40, 320, 170, ("lbl", "我們的模組"), ("mono", "of_match[] = {"), ("mono", '  { .compatible = "bitexact,npu" },'),
          ("mono", "};"), ("mono", ".probe = bitexact_npu_probe"), kind="model")
    f.box(400, 80, 220, 80, ("lbl", "核心"), ("sm", "兩邊的字串相同嗎？"), kind="guest", center=True)
    f.arrow((322, 120), (398, 120)).arrow((698, 120), (622, 120))
    f.text(360, 108, "開機時", "sm", "middle").text(660, 108, "載入時", "sm", "middle")
    f.arrow((510, 162), (510, 244))
    f.text(525, 208, "相同 → 呼叫 probe", "key")
    f.box(400, 246, 220, 44, ("mono", "probe(pdev)"), kind="model", center=True)
    f.text(20, 326, "誰先來都可以：先有裝置再載入模組，或反過來，核心都會再對一次。兩邊互相不知道對方存在。", "key")
    return f


def where():
    f = Fig(300, "同樣一個位址 0x10010000 寫在哪裡：韌體寫死在程式裡，換一塊板子要重編；Linux 寫在裝置樹裡，換板子只換裝置樹，核心與驅動都不變")
    f.text(20, 30, "韌體（第 18 章）", "lbl").text(20, 170, "Linux", "lbl")
    f.box(20, 44, 300, 56, ("mono", "#define NPU_BASE_ADDR 0x10010000"), ("sm", "位址編進程式裡"), kind="host", center=True)
    f.box(420, 44, 200, 56, ("lbl", "板子 A"), kind="guest", center=True).arrow((322, 72), (418, 72))
    f.box(760, 44, 200, 56, ("lbl", "板子 B"), ("sm", "NPU 在別的位址"), kind="guest", center=True)
    f.text(690, 77, "✗ 要重編", "bad", "middle")
    f.box(20, 186, 300, 56, ("lbl", "同一份核心、同一個 .ko"), ("sm", "裡面沒有位址"), kind="model", center=True)
    for x, t in ((420, "板子 A 的裝置樹"), (760, "板子 B 的裝置樹")):
        f.box(x, 186, 200, 56, ("lbl", t), ("sm", "reg = <…>"), stroke="key", center=True)
    f.arrow((322, 214), (418, 214)).line((370, 214), (370, 260), (860, 260)).arrow((860, 260), (860, 244))
    f.text(20, 290, "PC 的 PCI 裝置會自己報到，不用寫。SoC 裡的裝置沒有這個本事，所以要有一張表。", "key")
    return f


def ioremap():
    f = Fig(330, "核心也活在虛擬位址裡：probe 請核心把實體位址 0x10010000 那一頁對應到一個虛擬位址，之後用 readl 讀；讀到的東西會走到 QEMU 的 NPU 裝置")
    f.text(130, 26, "核心的虛擬位址", "lbl", "middle").text(500, 26, "實體位址", "lbl", "middle")
    for y, t, c, op in ((40, "核心的程式", G, 0.25), (90, "核心的資料", G, 0.25), (170, "npu->regs", M, 0.45)):
        rect(f, 20, y, 220, 40, c, op)
        f.text(130, y + 25, t, "mono" if "->" in t else "sm", "middle")
    for y, t, c, op in ((40, "RAM（0x80200000 起）", G, 0.25), (170, "0x10010000", M, 0.45), (230, "0x10000000 UART", G, 0.15)):
        rect(f, 390, y, 220, 90 if y == 40 else 40, c, op)
        f.text(500, y + (50 if y == 40 else 25), t, "mono" if t.startswith("0x") else "sm", "middle")
    f.arrow((242, 60), (388, 70)).arrow((242, 110), (388, 100)).arrow((242, 190), (388, 190))
    f.text(315, 180, "ioremap", "mono", "middle")
    f.box(720, 162, 280, 56, ("lbl", "QEMU 的 NPU 裝置"), ("sm", "第 45 章的外殼 → C++ 模型"), kind="model", center=True)
    f.arrow((612, 190), (718, 190))
    f.text(20, 300, "readl(npu->regs + 0) → 0x4E505530，就是「NPU0」。", "key")
    f.text(20, 322, "npu->regs 不是一般的指標：要用 readl，它保證剛好讀 4 個位元組、讀一次、不和前後的讀寫對調。", "sm")
    return f


def module():
    f = Fig(300, "一般程式是完整的執行檔，有 main，出錯只死它自己；核心模組是還沒連結完的目的檔，載入時才在核心裡補上位址，從此就是核心的一部分，出錯是整台機器出錯")
    f.text(20, 26, "一般程式", "lbl").text(540, 26, "核心模組", "lbl")
    f.box(20, 40, 130, 50, ("mono", "hello.c"), kind="host", center=True).arrow((152, 65), (208, 65))
    f.box(210, 40, 250, 50, ("lbl", "hello"), ("sm", "連結完了，自己就能跑"), kind="host", center=True)
    f.box(540, 40, 150, 50, ("mono", "bitexact_npu.c"), kind="model", center=True).arrow((692, 65), (748, 65))
    f.box(750, 40, 270, 50, ("lbl", "bitexact_npu.ko"), ("sm", "還缺 devm_kzalloc 等的位址"), kind="model", center=True)
    f.arrow((335, 92), (335, 128)).arrow((885, 92), (885, 128))
    rect(f, 210, 130, 250, 60, H, 0.3)
    f.text(335, 165, "自己的位址空間", "sm", "middle")
    rect(f, 540, 130, 480, 60, G, 0.2)
    f.text(560, 165, "核心", "lbl")
    rect(f, 750, 138, 260, 44, M, 0.45)
    f.text(880, 165, "載入時在這裡連結完", "sm", "middle")
    for i, (a, b) in enumerate((("從 main 開始，做完就結束", "沒有 main：核心需要時才來叫它"), ("寫錯：只有它被殺掉", "寫錯：整台機器一起壞"),
                               ("有 C 函式庫", "沒有。用核心自己的函式"))):
        f.text(20, 222 + i * 24, a, "sm").text(540, 222 + i * 24, b, "bad" if i == 1 else "sm")
    f.text(20, 294, "所以模組要配「它要載進去的那一份核心」編。給錯的話，核心拒絕載入（Exec format error）。", "key")
    return f


def devm():
    f = Fig(310, "probe 依序拿到記憶體、位址範圍、虛擬位址的對應；中途失敗或裝置拿掉時，核心照相反的順序歸還，和 C++ 的解構相同")
    f.text(180, 26, "probe 拿到的東西", "lbl", "middle").text(640, 26, "核心替這個裝置記的清單", "lbl", "middle")
    items = ("npu 這塊記憶體", "0x10010000 這一段歸我", "虛擬位址的對應")
    for i, t in enumerate(items):
        y = 44 + i * 52
        f.box(20, y, 320, 40, ("sm", f"{i + 1}　{t}"), kind="model")
        f.arrow((342, y + 20), (478, y + 20))
        f.box(480, y, 320, 40, ("sm", f"{i + 1}　要還的：{t}"), kind="guest")
    f.box(20, 202, 320, 40, ("lbl", "ID 不對 → return -ENODEV"), kind="host", center=True)
    f.arrow((342, 222), (478, 222))
    f.text(490, 227, "return 就好，不用自己還", "key")
    f.line((820, 168), (850, 168), (850, 64)).arrow((850, 64), (820, 64))
    f.text(862, 100, "照 3、2、1", "key").text(862, 122, "還回去", "key")
    f.text(20, 276, "devm_ 開頭的函式都這樣。C++ 是離開 { } 時解構；這裡是裝置拿掉、或 probe 失敗時。", "key")
    f.text(20, 300, "以前要在每一個失敗的地方自己還，順序錯了、漏了一個，平常完全看不出來。", "sm")
    return f


def kasan():
    f = Fig(320, "KASAN 替每 8 個位元組記一個影子位元組。配 13 個位元組：影子是 00 05，後面是 fc。寫第 14 個位元組時，編譯器加的檢查看到第二格只有前 5 個能碰，當場報告")
    f.text(20, 28, "kmalloc(13)：配置器給的那一格其實有 16 個位元組，後面緊接著別人的", "lbl")
    for i in range(24):
        x = 20 + i * 41 + (i // 8) * 6
        c, op = (H, 0.45) if i < 13 else (("var(--bad)", 0.55) if i == 13 else ("var(--muted)", 0.15))
        rect(f, x, 44, 37, 34, c, op)
        f.text(x + 18.5, 66, str(i), "sm", "middle")
    f.text(20 + 13 * 41 + 6 + 18.5, 98, "p[13] = 1", "bad", "middle")
    f.text(20, 136, "影子：每 8 個位元組配 1 個", "lbl")
    for i, (v, s) in enumerate((("00", "8 個都能碰"), ("05", "只有前 5 個能碰"), ("fc", "都不能碰"))):
        x = 20 + i * 334
        rect(f, x, 150, 322, 40, K if i == 1 else "var(--muted)", 0.25)
        f.text(x + 20, 175, v, "mono").text(x + 70, 175, s, "sm")
    f.text(20, 226, "編譯器在每一次讀寫前面加：查影子 → p[13] 是第 2 格的第 6 個，只有前 5 個能碰 → 報告。", "key")
    f.text(20, 262, "平常的核心：寫得進去，沒有人說話。這一次剛好落在空位裡；再多寫 3 個，改到的就是別人的資料。", "bad")
    f.text(20, 288, "不在這張圖裡的一種：devm_kzalloc 會先把大小湊滿整格才去配，尾端多寫幾個位元組，KASAN 看不出來（真的試過）。", "sm")
    return f


def tools():
    f = Fig(300, "五種錯誤各由哪個工具抓到：編譯器、sparse、KASAN、kmemleak、lockdep。每種工具只看得到一種錯，所以要一起開")
    cols = ((330, "編譯", "編譯器"), (470, "靜態檢查", "sparse"), (610, "執行時", "KASAN"), (750, "執行時", "kmemleak"), (890, "執行時", "lockdep"))
    for x, a, b in cols:
        f.text(x + 55, 24, a, "sm", "middle").text(x + 55, 44, b, "lbl", "middle")
    rows = (("型別、沒用到的變數", 0, "第 48 章"), ("直接用指標讀暫存器", 1, "第 48 章"), ("多寫一個位元組", 2, "第 48 章"),
            ("配了沒有還", 3, "第 48 章"), ("鎖的順序會卡住", 4, "第 53 章"))
    for i, (t, hit, ch) in enumerate(rows):
        y = 58 + i * 38
        f.text(20, y + 21, t, "lbl")
        f.text(230, y + 21, ch, "sm")
        for j, (x, *_) in enumerate(cols):
            rect(f, x, y, 110, 30, "var(--ok)" if j == hit else "var(--muted)", 0.4 if j == hit else 0.06)
            if j == hit:
                f.text(x + 55, y + 20, "抓到", "ok", "middle")
    f.text(20, 280, "右邊三個在 build_linux.sh --debug 的那一份核心裡。開機從 0.5 秒變 4 秒，所以和平常用的分開。", "key")
    return f
