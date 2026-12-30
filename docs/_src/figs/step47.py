"""第 47 章的圖（在 QEMU 裡開 Linux）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def levels():
    f = Fig(330, "韌體獨佔整台機器，全部在 M-mode；Linux 分成三層：OpenSBI 在 M-mode，核心在 S-mode，一般程式在 U-mode，越上面能做的事越少")
    f.text(170, 26, "以前：韌體（第 18 章）", "lbl", "middle").text(690, 26, "現在：Linux", "lbl", "middle")
    f.box(40, 210, 260, 70, ("lbl", "npu_demo"), ("sm", "什麼位址都能讀寫"), kind="host", center=True)
    rect(f, 40, 50, 260, 140, "var(--muted)", 0.06, True)
    f.text(170, 125, "這兩層不存在", "sm", "middle")
    rows = ((50, "U", "一般程式", "init 與之後的每一支", "只看得到自己的記憶體", "host"),
            (130, "S", "Linux 核心", "找裝置、分配記憶體、排程", "管虛擬記憶體，管不到 M 的東西", "guest"),
            (210, "M", "OpenSBI", "QEMU 內附的韌體", "什麼都能做，做的事很少", "guest"))
    for y, m, t, s, can, kind in rows:
        f.box(400, y, 280, 70, ("lbl", t), ("sm", s), kind=kind, center=True)
        f.text(385, y + 41, m, "key", "end").text(700, y + 41, can, "sm")
    f.text(25, 251, "M", "key", "end")
    f.text(40, 316, "三層是 CPU 裡的兩個位元。核心把控制權交給程式時把它調低，程式自己調不回來。", "key")
    return f


def boot():
    f = Fig(330, "從通電到關機：QEMU 把三樣東西放進 RAM，OpenSBI 準備好之後跳到核心，核心找裝置、解開 initramfs、執行 init，init 跑完指定的程式後關機")
    xs = (20, 230, 440, 650, 860)
    steps = (("QEMU", ("放好三樣東西，", "從頭開始執行"), "guest"), ("OpenSBI", ("設好 M-mode，", "跳到核心"), "guest"),
             ("核心", ("讀裝置樹、找裝置", "解開 initramfs"), "guest"), ("init", ("掛 /dev、/proc、/sys", "跑一支程式"), "model"), ("關機", ("QEMU 結束", ""), "guest"))
    mode = ("", "M", "S", "U", "")
    says = ("", "OpenSBI v1.8.1", "Linux version…", "init: result 0", "Power down")
    for i, (x, (t, s, k)) in enumerate(zip(xs, steps)):
        f.box(x, 40, 160, 80, ("lbl", t), *(("sm", v) for v in s if v), kind=k, center=True)
        if mode[i]:
            f.text(x + 80, 28, f"{mode[i]}-mode", "key", "middle")
        if i < 4:
            f.arrow((x + 162, 80), (xs[i + 1] - 2, 80))
        if says[i]:
            f.text(x + 80, 146, says[i], "mono", "middle")
    f.text(20, 146, "它印的字：", "sm")
    f.text(20, 196, "QEMU 放進 RAM 的三樣東西", "lbl")
    for x, t, s in ((20, "核心映像", "2.3 MB。自己建的"), (365, "initramfs", "一個壓平的目錄：init 與要跑的程式"), (710, "裝置樹", "這塊板子有什麼。QEMU 產生的")):
        f.box(x, 212, 310, 56, ("lbl", t), ("sm", s), stroke="key", center=True)
    f.text(20, 306, "沒有硬碟、沒有發行版。整個過程約半秒，所以每一項測試都可以重新開機。", "key")
    return f


def ecall():
    f = Fig(310, "同一條 ecall 指令，在 U-mode 執行會進到核心，在 S-mode 執行會進到 OpenSBI；去哪裡由 medeleg 暫存器決定")
    for y, m, t, k in ((30, "U", "程式", "host"), (120, "S", "核心", "guest"), (210, "M", "OpenSBI", "guest")):
        f.text(20, y + 28, m, "key")
        f.box(50, y, 170, 44, ("lbl", t), kind=k, center=True)
    f.arrow((135, 76), (135, 118)).arrow((135, 166), (135, 208))
    f.text(150, 102, "ecall", "mono").text(150, 192, "ecall", "mono")
    f.text(300, 48, "「幫我把這幾個字印出來」：系統呼叫，write 是 64 號", "sm")
    f.text(300, 102, "cause = 8", "mono").text(400, 102, "從 U 來的 ecall，交給 S 處理", "sm")
    f.text(300, 138, "「幫我關機」「幫我設計時器」：SBI 呼叫", "sm")
    f.text(300, 192, "cause = 9", "mono").text(400, 192, "從 S 來的 ecall，留在 M 處理", "sm")
    f.text(300, 228, "第 37 章：FreeRTOS 的 ecall 是 cause = 11，從 M 來、留在 M", "sm")
    f.text(20, 284, "OpenSBI 開機時印的 MEDELEG 就是這張分工表：0xf4b509 的第 8 位是 1（交給 S），第 9 位是 0（自己留著）。", "key")
    return f


def vm():
    f = Fig(330, "兩支程式的 x 都在虛擬位址 0x83000，各自的分頁表指到不同的實體頁；沒有寫在分頁表裡的位址，一碰就是 page fault")
    for y, t, v, dst in ((40, "爸爸", "x = 1", 60), (180, "小孩", "x = 2", 160)):
        f.box(20, y, 200, 90, ("lbl", t), ("mono", "0x83000"), ("sm", v), kind="host", center=True)
        f.box(330, y, 230, 90, ("lbl", "它的分頁表"), ("mono", "0x83 → 某一頁"), ("sm", "核心寫的，程式看不到"), kind="guest", center=True)
        f.arrow((222, y + 45), (328, y + 45))
        f.arrow((562, y + 45), (738, dst + 20))
    f.text(860, 28, "實體的 RAM", "lbl", "middle")
    for y, t, c in ((40, "", "var(--muted)"), (60, "x = 1", H), (100, "", "var(--muted)"), (160, "x = 2", H), (200, "", "var(--muted)"), (230, "核心", G)):
        rect(f, 740, y, 240, 40 if t else 20, c, 0.35 if t else 0.08)
        if t:
            f.text(860, y + 25, t, "sm", "middle")
    f.text(20, 300, "小孩寫 0x80200000：分頁表裡沒有這一頁，CPU 發出 page fault（cause = 15），核心殺掉它。爸爸不受影響。", "key")
    f.text(20, 324, "以前韌體寫錯位址，壞的是整台機器。", "sm")
    return f


def ablation():
    f = Fig(340, "把核心的設定一次拿掉一項，看它停在哪裡。結束碼每次都是 0，所以不能靠它判斷")
    xs = (260, 420, 580, 740, 900)
    for x, t in zip(xs, ("OpenSBI", "核心開機", "找到 init", "init 執行", "關機")):
        f.text(x, 24, t, "lbl", "middle")
    rows = (("什麼都沒拿掉", 4, "ok", ""),
            ("BLK_DEV_INITRD", 1, "bad", "panic：No working init found"),
            ("BINFMT_ELF", 1, "bad", "panic：同上。檔案在，但不認得 ELF"),
            ("FPU", 2, "bad", "panic：init 被訊號 4 殺掉"),
            ("DEVTMPFS", 3, "bad", "init 掛不上 /dev"),
            ("SERIAL_8250_CONSOLE", 4, "bad", ""))
    for i, (n, upto, cls, why) in enumerate(rows):
        y = 40 + i * 42
        f.text(20, y + 20, n, "sm" if i == 0 else "mono")
        c = "var(--ok)" if cls == "ok" else H
        last = i == 5
        rect(f, 200, y, xs[upto] - 200 + 60, 28, "var(--muted)" if last else c, 0.12 if last else 0.35, last)
        if last:
            rect(f, 200, y, 120, 28, H, 0.35)
            f.text(620, y + 19, "其實全部都做完了，只是一個字都看不到", "bad", "middle")
        elif why:
            f.text(xs[upto] + 72, y + 19, why, "bad")
    f.text(20, 312, "六種情況 QEMU 的結束碼都是 0：panic 之後重開、關機，對它來說都是正常結束。", "key")
    f.text(20, 334, "所以 run_linux.sh 看的是 init 印的那一行，沒看到就說停在哪一段。", "sm")
    return f


def config():
    f = Fig(250, "核心設定的流程：tinyconfig 全部關掉，加上我們的 17 項，設定工具補齊相依的選項；相依不滿足的會被默默拿掉，所以要逐行檢查")
    f.box(20, 60, 190, 70, ("lbl", "tinyconfig"), ("sm", "能關的全部關掉"), kind="guest", center=True)
    f.text(228, 100, "＋", "lbl")
    f.box(260, 60, 190, 70, ("lbl", "virt.config"), ("sm", "17 項，每項一句理由"), kind="model", center=True)
    f.arrow((452, 95), (508, 95))
    f.box(510, 60, 200, 70, ("lbl", "核心的設定工具"), ("sm", "補齊相依的選項"), kind="guest", center=True)
    f.arrow((712, 95), (768, 95))
    f.box(770, 60, 250, 70, ("lbl", "逐行檢查：都還在嗎？"), ("sm", "不在 → 說出是哪一項，不建"), stroke="key", center=True)
    f.text(20, 176, "例子：加一行 CONFIG_KASAN=y（抓記憶體錯誤的工具），設定工具把它拿掉，一個字都沒說。", "bad")
    f.text(20, 200, "因為 tinyconfig 選了一個太省的記憶體配置器，和它不能一起開。", "sm")
    f.text(20, 236, "沒有檢查的話，會以為工具開著、測試也都沒有警告，其實什麼都沒在看。", "key")
    return f
