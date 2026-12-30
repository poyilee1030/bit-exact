"""第 44 章的圖（QEMU 裡的板子）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def memmap():
    f = Fig(392, "模擬器的 System 與 QEMU 的板子，每一個零件都在相同的位址；QEMU 那一側除了 tohost 都是現成的零件")
    f.text(20, 26, "位址", "sm").text(200, 26, "模擬器的 System", "lbl").text(620, 26, "QEMU 的 -M bitexact", "lbl")
    rows = (("0x0200_0000", "CLINT：msip、mtimecmp、mtime", "兩個 ACLINT 裝置（同樣的位址）", "guest", False),
            ("0x1000_0000", "Console", "16550 UART", "guest", False),
            ("0x1001_0000", "NpuDevice", "Step 45", "", True),
            ("0x8000_0000", "Ram，16 MiB", "RAM，16 MiB", "guest", False),
            ("tohost 符號的位址", "ToHost，8 個位元組", "bitexact-tohost（Step 43）", "model", False))
    for i, (addr, a, b, kind, dash) in enumerate(rows):
        y = 40 + i * 62
        f.text(20, y + 30, addr, "mono" if addr[0] == "0" else "sm")
        f.box(200, y, 380, 48, ("lbl", a), kind="model", center=True)
        if dash:
            rect(f, 620, y, 400, 48, G, 0.05, True)
            f.text(820, y + 30, b, "sm", "middle")
        else:
            f.box(620, y, 400, 48, ("lbl", b), kind=kind, center=True)
        f.line((582, y + 24), (618, y + 24))
    f.text(20, 378, "韌體只認得位址。位址、暫存器的意思都一樣，它就分不出自己在哪裡跑。", "key")
    return f


def boot():
    f = Fig(330, "從 ELF 到結束：載入器把段放進 RAM，順便從符號表找到 tohost 的位址；核心的重設位址設成入口；韌體寫 tohost 就結束")
    f.box(20, 60, 170, 96, ("lbl", "韌體的 ELF"), ("sm", "段：程式與資料"), ("sm", "符號：tohost 在哪"), ("sm", "入口：_start"), kind="host", center=True)
    f.box(280, 24, 230, 48, ("lbl", "RAM"), ("sm", "段照位址放進去"), kind="guest", center=True)
    f.box(280, 84, 230, 48, ("lbl", "tohost 裝置"), ("sm", "疊在符號的位址上"), kind="model", center=True)
    f.box(280, 144, 230, 48, ("lbl", "核心的 resetvec"), ("sm", "重設之後從這裡開始"), kind="guest", center=True)
    f.arrow((192, 90), (278, 48)).arrow((192, 108), (278, 108)).arrow((192, 126), (278, 168))
    f.arrow((512, 168), (588, 168))
    f.box(590, 134, 190, 68, ("lbl", "韌體執行"), ("sm", "crt0、main"), kind="host", center=True)
    f.arrow((782, 168), (838, 168))
    f.box(840, 134, 180, 68, ("lbl", "寫 tohost"), ("sm", "QEMU 結束"), kind="model", center=True)
    f.raw('<path d="M930 206 V246 H400 V200" stroke="var(--muted)" fill="none" stroke-width="1.6" stroke-dasharray="4 3"/><path d="M400 194 l-5 10 h10 z" fill="var(--muted)"/>')
    f.text(664, 240, "system_reset：RAM 重新載入、核心回到入口", "sm", "middle")
    f.text(20, 290, "QEMU 的其他板子會先跑一小段 ROM，把核心編號、裝置樹的位址放進 a0、a1，再跳過去。", "sm")
    f.text(20, 314, "這裡不要那段 ROM：模擬器沒有，少一個不同的地方。", "key")
    return f


def wires():
    f = Fig(330, "板子上的線：CLINT 的兩條中斷線接到核心的 MSIP 與 MTIP，UART 不接中斷，NPU 的線在 Step 45 接到 MEIP；所有零件掛在同一條匯流排上")
    f.box(400, 20, 240, 96, ("lbl", "核心 RV32IM"), ("sm", "MSIP　　MTIP　　MEIP"), ("sm", "rv32i＋m、zicsr、pmp…"), kind="guest", center=True)
    f.raw('<rect x="60" y="180" width="920" height="16" rx="8" fill="var(--c-guest)" fill-opacity="0.35" stroke="var(--c-guest)"/>')
    f.text(990, 193, "匯流排", "sm") if False else None
    f.arrow((520, 118), (520, 178))
    f.text(530, 154, "讀、寫", "sm")
    for x, w, a, b, kind in ((60, 190, "CLINT", "計時器、軟體中斷", "guest"), (290, 160, "UART", "只收字", "guest"), (690, 130, "RAM", "16 MiB", "guest"), (850, 130, "tohost", "8 個位元組", "model")):
        f.box(x, 224, w, 56, ("lbl", a), ("sm", b), kind=kind, center=True)
        f.line((x + w / 2, 198), (x + w / 2, 222))
    rect(f, 490, 224, 160, 56, G, 0.05, True)
    f.text(570, 248, "NPU", "sm", "middle").text(570, 268, "Step 45", "sm", "middle")
    f.arrow((110, 222), (110, 52), (398, 52))
    f.arrow((150, 222), (150, 84), (398, 84))
    f.text(160, 46, "軟體中斷的線", "sm").text(160, 78, "計時器的線", "sm")
    f.raw('<path d="M660 252 H670 V68 H646" stroke="var(--muted)" fill="none" stroke-width="1.6" stroke-dasharray="4 3"/><path d="M642 68 l10 -5 v10 z" fill="var(--muted)"/>')
    f.text(680, 92, "NPU 的線：接到 MEIP（Step 45）", "sm")
    f.text(20, 316, "qemu_irq 就是一條線：一頭拉高，另一頭的函式被呼叫。像 Qt 的 signal 接 slot。", "key")
    return f


def page():
    f = Fig(420, "一頁 4 KiB 裡只要有一個位元組是裝置，整頁的讀寫都走慢的路。原本 tohost 和資料在同一頁，bench 要 2.45 秒；把資料移到下一頁，0.036 秒")
    f.text(20, 26, "每一次讀寫，QEMU 先問：這一頁全部都是 RAM 嗎？", "lbl")
    f.box(20, 42, 480, 54, ("lbl", "是：直接讀寫主機的記憶體"), ("sm", "幾條 x86 指令"), stroke="ok", center=True)
    f.box(540, 42, 480, 54, ("lbl", "不是：離開翻譯好的程式"), ("sm", "查位址表、判斷是 RAM 還是裝置、呼叫函式，再回來"), stroke="bad", center=True)

    def pages(y, title, time, cls, cells):
        f.text(20, y, title, "lbl")
        f.text(1020, y, time, cls, "end")
        for x, w, addr in ((20, 326, "0x80000000 那一頁"), (356, 326, "0x80001000 那一頁"), (692, 328, "0x80002000 那一頁")):
            f.raw(f'<rect x="{x}" y="{y + 14}" width="{w}" height="62" rx="4" fill="none" stroke="var(--line)"/>')
            f.text(x + 8, y + 92, addr, "mono" if False else "sm")
        for x, w, s, c in cells:
            rect(f, x, y + 22, w, 46, c, 0.45)
            f.text(x + w / 2, y + 50, s, "lbl", "middle")
    pages(140, "原本", "bench-O2：2.45 秒", "bad", ((28, 310, "程式", G), (364, 70, "tohost", M), (440, 234, ".data、.bss：全部變慢", "var(--bad)")))
    pages(280, "把 .data 移到下一頁", "bench-O2：0.036 秒", "ok", ((28, 310, "程式", G), (364, 70, "tohost", M), (700, 312, ".data、.bss", G)))
    f.text(20, 408, "改的只有連結腳本的一個對齊。答案一個位元都沒變，快了 68 倍；bitexact run 是 0.90 秒。", "key")
    return f


def clock():
    f = Fig(300, "模擬器的 mtime 是一步加 1，每次執行都一樣；QEMU 的 mtime 跟著主機的時鐘走，同樣的 100 格，跑掉的指令多很多，而且每次不同")
    f.text(20, 26, "工作的時間片：mtime 走 100 格", "lbl")
    f.text(20, 74, "模擬器", "lbl").text(20, 94, "一步加 1", "sm")
    for i in range(18):
        rect(f, 130 + i * 49, 54, 45, 44, M if i % 2 else G, 0.45)
        f.text(152 + i * 49, 81, "AB"[i % 2], "lbl", "middle")
    f.text(130, 120, "每段大約 100 條指令，每次執行都一樣", "ok")
    f.text(20, 170, "QEMU", "lbl").text(20, 190, "每秒一千萬格", "sm")
    x = 130
    for i, w in enumerate((330, 210, 280, 58)):
        rect(f, x, 150, w - 4, 44, M if i % 2 else G, 0.45)
        f.text(x + w / 2 - 2, 177, "AB"[i % 2], "lbl", "middle")
        x += w
    f.text(130, 216, "10 微秒裡跑了幾千到幾萬條，每次都不同", "bad")
    f.text(20, 256, "所以比輸出的時候，和時間有關的 stats 行不比；答案、順序、結束碼要完全相同。", "key")
    f.text(20, 280, "要每次都一樣，可以用 -icount 規定一條指令算幾奈秒（Step 46）。", "sm")
    return f


def race():
    f = Fig(330, "共用的計數器加 1 要三條指令。模擬器每一條之後都可能換人，所以會漏加；QEMU 只在一段翻譯好的程式之間換人，三條在同一段裡，永遠不會漏")
    f.text(20, 26, "shared++ 是三條指令：lw、addi、sw。迴圈編譯出來是這五條", "lbl")
    for y, title, note in ((44, "模擬器", "每一條之後都檢查中斷"), (170, "QEMU", "一段的開頭才檢查中斷")):
        f.text(20, y + 26, title, "lbl").text(20, y + 46, note, "sm")
        for i, s in enumerate(("lw", "addi i", "addi", "sw", "bnez")):
            f.box(230 + i * 118, y, 92, 48, ("mono", s), kind="model" if y < 100 else "guest", center=True)
        cuts = range(6) if y < 100 else (0, 5)
        for i in cuts:
            x = 217 + i * 118
            f.raw(f'<path d="M{x} {y - 6} V{y + 56}" stroke="var(--key)" stroke-width="2" stroke-dasharray="3 3"/>')
    f.text(230, 122, "黃色虛線：這裡可能換成另一個工作", "key")
    f.text(850, 66, "4000 次只剩 2784", "bad").text(850, 88, "漏加的看得見", "sm")
    f.text(850, 192, "4000 次剛好 4000", "ok").text(850, 214, "4000 萬次也一個不漏", "sm")
    f.text(20, 270, "這支程式是錯的，但是 QEMU 上的測試會全部通過。", "bad")
    f.text(20, 296, "QEMU 告訴你功能對不對；「換人的時機剛好很糟」這種錯，要靠逐條執行的模擬器、或真的晶片。", "key")
    return f
