"""第 43 章的圖（從原始碼建 QEMU、第一個裝置）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def bar(f, x, y, w, s, color, op=0.4, dash=False):
    rect(f, x, y, w, 40, color, op, dash)
    f.text(x + w / 2, y + 25, s, "lbl", "middle")


def shift():
    f = Fig(290, "沒有虛擬平台時，寫軟體的人要等晶片做好才能開始；有虛擬平台時，模型一寫好就能開始，晶片回來時驅動已經寫好了")
    f.text(20, 26, "沒有虛擬平台：軟體等晶片", "lbl")
    bar(f, 20, 40, 150, "規格、模型", M)
    bar(f, 176, 40, 490, "設計、驗證、製造", G, 0.2)
    bar(f, 672, 40, 330, "驅動、韌體", H)
    f.text(20, 136, "有虛擬平台：模型寫好，軟體就開工", "lbl")
    bar(f, 20, 150, 150, "規格、模型", M)
    bar(f, 176, 150, 490, "設計、驗證、製造", G, 0.2)
    bar(f, 176, 196, 330, "驅動、韌體（在 QEMU 裡跑）", H)
    bar(f, 672, 196, 110, "上真機", H)
    f.arrow((424, 268), (424, 240))
    f.text(434, 268, "寫驅動時發現規格少了東西，這時候改還來得及（Step 50 就會遇到）", "key")
    return f


def translate():
    f = Fig(400, "自己的模擬器一條一條解釋指令；QEMU 把一整段指令翻成主機的機器碼，第一次翻譯，之後直接重複執行，只有碰到裝置的位址才呼叫裝置的函式")
    f.text(20, 26, "bitexact run：每一條、每一次都要走一遍", "lbl")
    for i, s in enumerate(("取指令", "查解碼快取", "switch 到那一條", "做", "檢查中斷")):
        f.box(20 + i * 176, 40, 150, 44, ("lbl", s), kind="model", center=True)
        if i < 4:
            f.arrow((172 + i * 176, 62), (194 + i * 176, 62))
    f.raw('<path d="M800 88 V106 H95 V94" stroke="var(--muted)" fill="none" stroke-width="1.6"/><path d="M95 88 l-5 10 h10 z" fill="var(--muted)"/>')
    f.text(450, 124, "迴圈跑一百萬次，就繞一百萬圈", "sm", "middle")
    f.text(20, 168, "QEMU：一段翻譯一次，之後直接跑", "lbl")
    f.box(20, 184, 230, 104, ("sm", "一段 RISC-V（到跳躍為止）"), ("mono", "lw   a0, 0(a1)"), ("mono", "add  a2, a2, a0"), ("mono", "bne  a1, a3, loop"), kind="guest")
    f.arrow((252, 236), (356, 236))
    f.text(304, 226, "第一次才翻", "key", "middle")
    f.box(360, 184, 230, 104, ("sm", "主機的機器碼（x86），留著"), ("mono", "mov  …"), ("mono", "add  …"), ("mono", "jne  …"), kind="guest")
    f.raw('<path d="M592 210 H640 V262 H598" stroke="var(--muted)" fill="none" stroke-width="1.6"/><path d="M592 262 l10 -5 v10 z" fill="var(--muted)"/>')
    f.text(650, 232, "再來一次：直接執行", "ok")
    f.text(650, 254, "不用再看 RISC-V 那一邊", "sm")
    f.arrow((475, 290), (475, 330))
    f.box(330, 332, 290, 48, ("lbl", "位址是裝置？"), ("sm", "離開機器碼，呼叫那個裝置的 C 函式"), kind="model", center=True)
    f.text(650, 350, "這一章寫的就是這種函式", "key")
    f.text(650, 372, "所以裝置寫得慢，整台機器就慢", "sm")
    return f


def build():
    f = Fig(320, "建置腳本把釘住版本的 QEMU 原始碼、自己寫的 qemu/hw 與只有接線的 patch 合在一起，建出兩個執行檔，旁邊記下是用哪一份原始碼建的")
    f.box(20, 30, 270, 62, ("lbl", "QEMU v11.2.0 的原始碼"), ("sm", "照 commit 的雜湊抓，內容不會變"), kind="guest", center=True)
    f.box(20, 122, 270, 62, ("lbl", "qemu/hw/"), ("sm", "自己寫的裝置與板子"), kind="model", center=True)
    f.box(20, 214, 270, 62, ("lbl", "qemu/patches/"), ("sm", "改它的兩個檔案，各加一行"), kind="model", center=True)
    f.arrow((292, 61), (398, 132)).arrow((292, 153), (398, 153)).arrow((292, 245), (398, 174))
    f.text(346, 144, "放進", "sm", "middle")
    f.box(400, 104, 240, 98, ("lbl", "合起來的原始碼"), ("mono", "hw/bitexact/*.c"), ("mono", "hw/meson.build  +1"), ("mono", "hw/Kconfig      +1"), center=True)
    f.arrow((642, 153), (738, 153))
    f.text(690, 144, "ninja", "sm", "middle")
    f.box(740, 104, 280, 98, ("lbl", "~/.local/qemu/"), ("mono", "bin/qemu-system-riscv32"), ("mono", "bin/qemu-system-riscv64"), ("mono", ".qemu-stamp"), kind="guest", center=True)
    f.arrow((880, 204), (880, 240))
    f.text(1020, 262, ".qemu-stamp：版本＋qemu/ 的雜湊", "key", "end")
    f.text(1020, 284, "一樣就馬上結束，改了一個字就重建", "sm", "end")
    f.text(20, 308, "裝置接在固定的位址上，QEMU 沒有從外面掛進來的方法，所以要和它一起編。", "sm")
    return f


def inherit():
    f = Fig(262, "ToHostState 在記憶體裡的樣子：最前面是父類別 SysBusDevice，後面是自己的欄位，所以同一個指標可以當成父類別用；和 C++ 的單一繼承相同")
    f.text(20, 26, "C++ 的 class ToHost : public SysBusDevice，用 C 寫出來", "lbl")
    x = 20
    for w, name, note, c in ((470, "parent_obj", "SysBusDevice：接在匯流排上的裝置", G), (170, "mmio", "一塊位址", M), (190, "reg[2]", "低、高 32 位元", M), (150, "done", "結束了沒", M)):
        rect(f, x, 60, w, 62, c, 0.3)
        f.text(x + w / 2, 87, name, "lbl", "middle")
        f.text(x + w / 2, 108, note, "sm", "middle")
        x += w + 6
    f.raw('<path d="M20 126 V160" stroke="var(--key)" stroke-width="2"/><path d="M20 124 l-5 10 h10 z" fill="var(--key)"/>')
    f.text(32, 154, "同一個位址，兩種看法", "key")
    f.text(20, 192, "SYS_BUS_DEVICE(s)", "mono").text(260, 192, "當成父類別看：轉成 SysBusDevice*", "sm")
    f.text(20, 218, "BITEXACT_TOHOST(obj)", "mono").text(260, 218, "當成自己看。兩個都會在執行時查型別，像 qobject_cast；型別不對就停下來", "sm")
    f.text(20, 248, "所以 parent_obj 一定要放第一個：放在後面，兩種看法的位址就差了一截。", "key")
    return f


def life():
    f = Fig(420, "一個裝置從登記型別到出現在位址上：程式啟動時登記名字，第一次用到時填好函式表，建立物件時做一塊位址，realize 後生效，最後板子把它擺到位址上")
    f.text(20, 26, "誰呼叫", "sm").text(250, 26, "這一章寫的函式", "sm").text(640, 26, "C++／Qt 裡像什麼", "sm")
    rows = (("QEMU 啟動，main 之前", "tohost_register", "登記名字 \"bitexact-tohost\"", "Q_DECLARE_METATYPE、工廠的登記表", "guest"),
            ("第一次用到這個型別", "tohost_class_init", "填函式指標：重設時叫誰", "編譯器幫你做的虛擬函式表", "guest"),
            ("板子：qdev_new(名字)", "tohost_init", "做一塊 8 個位元組的位址", "建構子", "model"),
            ("板子：realize", "（沒有）", "檢查屬性、要資源；這裡不需要", "會失敗的 init()", "model"),
            ("板子：mmio_map(位址)", "（沒有）", "擺到 0x80001000，從此讀寫得到", "bus.add(0x80001000, &tohost)", "model"))
    for i, (who, fn, what, cpp, kind) in enumerate(rows):
        y = 40 + i * 74
        f.box(20, y, 200, 54, ("sm", who), kind=kind, center=True)
        f.box(250, y, 360, 54, ("mono", fn), ("sm", what), kind="model" if fn[0] != "（" else "", center=True)
        f.arrow((222, y + 27), (248, y + 27))
        f.text(640, y + 32, cpp, "sm")
        if i < 4:
            f.arrow((120, y + 56), (120, y + 72))
    f.text(1020, 400, "之後才輪到 tohost_read、tohost_write", "key", "end")
    return f


def access():
    f = Fig(400, "一筆 qtest 的寫入：測試程式把一行字寫進管線，QEMU 照第一個核心看到的位址表找到 tohost，呼叫 tohost_write；它只登記要結束，主迴圈稍後才真的結束，測試程式讀到結束碼")
    f.text(20, 24, "測試程式", "lbl").text(300, 24, "QEMU", "lbl")
    f.raw('<path d="M272 36 V372" stroke="var(--line)" stroke-dasharray="4 3"/>')
    f.box(20, 44, 226, 56, ("mono", "writel 0x80001000 0xb"), ("sm", "一行字，走標準輸入"), kind="host", center=True)
    f.arrow((248, 72), (298, 72))
    f.box(300, 44, 200, 56, ("lbl", "qtest"), ("sm", "看懂這一行"), kind="guest", center=True)
    f.arrow((502, 72), (548, 72))
    f.box(550, 44, 220, 56, ("lbl", "第一個核心的位址表"), ("sm", "0x80001000 是誰？"), kind="guest", center=True)
    f.arrow((772, 72), (818, 72))
    f.box(820, 44, 200, 56, ("mono", "tohost_write()"), ("sm", "offset 0，value 0xb"), kind="model", center=True)
    f.box(820, 150, 200, 56, ("lbl", "登記：請結束，1"), ("sm", "函式照常返回"), kind="model", center=True)
    f.arrow((920, 102), (920, 148))
    f.arrow((818, 178), (248, 178))
    f.text(530, 170, "OK：寫入做完了，QEMU 還活著", "ok", "middle")
    f.box(20, 150, 226, 56, ("lbl", "讀到 OK"), kind="host", center=True)
    f.arrow((920, 208), (920, 258))
    f.box(820, 260, 200, 56, ("lbl", "主迴圈"), ("sm", "看到登記，關掉機器"), kind="guest", center=True)
    f.arrow((818, 288), (248, 288))
    f.text(530, 280, "tohost: test 5 failed，結束碼 1", "bad", "middle")
    f.box(20, 260, 226, 56, ("lbl", "等到它結束"), ("sm", "比對結束碼與訊息"), kind="host", center=True)
    f.box(550, 336, 220, 44, ("sm", "Step 44：真的核心執行 sw"), center=True)
    f.arrow((660, 334), (660, 104), dash=True)
    f.text(20, 392, "核心與測試程式走的是同一張位址表，所以現在測過的，之後核心也用得到。", "key")
    return f


def overlap():
    f = Fig(300, "RAM 佔 16 MiB，tohost 疊在上面的 8 個位元組，優先權比較高；從上面看下去，位址分成三段：RAM、tohost、RAM")
    f.text(20, 26, "疊起來", "lbl")
    f.text(20, 64, "優先權 1", "sm")
    rect(f, 420, 44, 90, 34, M, 0.5)
    f.text(465, 66, "tohost", "lbl", "middle")
    f.text(522, 66, "8 個位元組（圖上放大了）", "sm")
    f.text(20, 114, "優先權 0", "sm")
    rect(f, 110, 92, 910, 34, G, 0.3)
    f.text(255, 114, "RAM", "lbl", "middle")
    f.raw('<path d="M420 78 V204 M510 78 V204" stroke="var(--muted)" stroke-dasharray="4 3"/>')
    f.text(20, 160, "往下看，先碰到誰就是誰", "key")
    f.text(20, 194, "看到的", "lbl")
    for x, w, s, c, a in ((110, 306, "RAM", G, "0x80000000"), (420, 90, "tohost", M, "0x80001000"), (514, 506, "RAM", G, "0x80001008")):
        rect(f, x, 204, w, 34, c, 0.5 if c == M else 0.3)
        f.text(x + w / 2, 226, s, "lbl", "middle")
        f.text(x, 256, a, "mono")
    f.text(20, 288, "優先權寫反，tohost 就被 RAM 蓋住：寫得進去、讀得回來，但永遠不會結束。", "bad")
    return f


def filters():
    f = Fig(300, "一筆寫入要過三關：寬度是不是 4、是不是低的那一半、值是不是 0；都過了才結束模擬，值是 1 就通過，奇數是第幾項失敗，偶數是不支援")
    xs = (20, 270, 520)
    for x, (a, b) in zip(xs, (("寬度是 4？", "QEMU 照 .valid 擋"), ("低的那一半？", "offset 是 0"), ("不是 0？", "0 表示還沒有結果"))):
        f.box(x, 40, 200, 60, ("lbl", a), ("sm", b), kind="guest" if x == 20 else "model", center=True)
        f.arrow((x + 202, 70), (x + 248, 70))
        f.text(x + 225, 60, "是", "ok", "middle")
        f.arrow((x + 100, 102), (x + 100, 148))
        f.text(x + 110, 130, "否", "sm")
    for x, s in zip(xs, ("不理它；核心會收到例外", "記住，可以讀回來", "記住，繼續跑")):
        f.box(x, 150, 200, 40, ("sm", s), center=True)
    f.box(770, 40, 250, 60, ("lbl", "結束模擬"), ("sm", "只算第一次"), kind="model", center=True)
    for i, (v, s, c) in enumerate((("1", "通過，結束碼 0", "ok"), ("0xb = (5 << 1) | 1", "第 5 項失敗，結束碼 1", "bad"), ("0x80002000（偶數）", "不支援，結束碼 1", "bad"))):
        y = 128 + i * 44
        f.text(770, y, v, "mono")
        f.text(770, y + 18, s, c)
    f.text(20, 236, "第一關不是自己寫的 if，是填在表裡的兩個數字。拿掉它，", "sm")
    f.text(20, 258, "只寫 1 個位元組也會結束模擬，測試馬上指出是哪一筆。", "sm")
    f.text(20, 288, "協定和模擬器的 ToHost 相同，所以韌體不用知道自己在哪裡跑。", "key")
    return f


def jobs():
    f = Fig(250, "CI 分成兩個同時跑的工作：原本的一個跑 core 這一組，新的一個只跑 qemu 這一組；兩個都過才算過")
    f.box(20, 90, 150, 60, ("lbl", "push、PR"), kind="host", center=True)
    f.arrow((172, 110), (238, 62)).arrow((172, 130), (238, 180))
    f.box(240, 30, 560, 62, ("lbl", "regress：--group core"), ("sm", "Spike、Verilator、交叉編譯器；完整版 58 項。每晚已經要 39 到 55 分鐘"), kind="guest", center=True)
    f.box(240, 150, 560, 62, ("lbl", "qemu：--group qemu"), ("sm", "只要一般的編譯器；3 項。QEMU 建好的那一份放快取"), kind="model", center=True)
    f.arrow((802, 61), (868, 110)).arrow((802, 181), (868, 130))
    f.box(870, 90, 150, 60, ("lbl", "都過才合併"), stroke="ok", center=True)
    f.text(20, 240, "跑的是同一支 scripts/regress.sh，所以在自己的電腦上也跑得出一樣的結果。", "key")
    return f
