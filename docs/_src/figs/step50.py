"""第 50 章的圖（NPU 的 DMA 視窗）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"
OK, BAD, MUTED = "var(--ok)", "var(--bad)", "var(--muted)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def memory(f, y, title):
    """一條記憶體：核心的、緩衝區、別人的。"""
    f.text(20, y - 12, title, "lbl")
    for x, w, t, c in ((20, 260, "核心的資料", MUTED), (284, 440, "", M), (728, 292, "別的程式的資料", H)):
        rect(f, x, y, w, 56, c, 0.12 if c != H else 0.25)
        if t:
            f.text(x + w / 2 + (30 if c == H else 0), y + 33, t, "lbl", "middle")
    rect(f, 290, y + 6, 90, 44, K, 0.35); f.text(335, y + 33, "層紀錄", "lbl", "middle")
    rect(f, 386, y + 6, 70, 44, H, 0.35); f.text(421, y + 33, "輸入", "lbl", "middle")


def escape():
    f = Fig(320, "沒有視窗時，輸出的起點在緩衝區尾端、長度由層紀錄決定，512 個位元組有一半寫到緩衝區外面，NPU 照樣說 DONE；有視窗時啟動就被拒絕，錯誤碼 5")
    memory(f, 50, "以前：NPU 只問「是不是 RAM」")
    rect(f, 660, 56, 130, 44, BAD, 0.5); f.text(691, 83, "輸出", "lbl", "middle").text(757, 83, "512", "lbl", "middle")
    f.line((724, 40), (724, 116))
    f.text(800, 128, "256 個位元組寫出去了，STATUS 照樣是 DONE", "bad", "middle")
    memory(f, 190, "現在：還要問「是不是在視窗裡」")
    rect(f, 660, 196, 130, 44, MUTED, 0.08, True); f.text(691, 223, "輸出", "sm", "middle").text(757, 223, "✗", "bad", "middle")
    f.line((284, 178), (284, 262)).line((724, 178), (724, 262))
    f.text(284, 280, "DMA_BASE", "mono", "middle").text(724, 280, "DMA_LIMIT", "mono", "middle")
    f.text(504, 280, "ERROR，錯誤碼 5，什麼都沒寫", "ok", "middle")
    f.text(20, 310, "起點合法，不代表整段合法：輸出多長是層紀錄說的，而層紀錄是程式給的。", "key")
    return f


def gap():
    f = Fig(340, "驅動先檢查、再啟動 NPU，中間有空隙，另一支程式可以在這時改掉層紀錄；NPU 把層紀錄讀進自己裡面再檢查，用的就是檢查過的那一份")
    f.text(20, 28, "做法一：驅動讀層紀錄、算出輸出多大、覺得沒問題，才啟動", "lbl")
    for x, w, t, c in ((20, 200, "驅動檢查：512，可以", M), (520, 160, "寫 START", M), (684, 336, "NPU 讀層紀錄，照它寫出 60000", BAD)):
        rect(f, x, 44, w, 40, c, 0.4); f.text(x + w / 2, 69, t, "lbl", "middle")
    rect(f, 228, 44, 284, 40, MUTED, 0.05, True); f.text(370, 69, "空隙", "bad", "middle")
    rect(f, 250, 100, 240, 40, H, 0.4); f.text(370, 125, "同一支程式的另一條執行緒", "lbl", "middle")
    f.arrow((370, 98), (370, 88))
    f.text(500, 125, "把層紀錄改成很大的一層。記憶體是共用的，攔不住。", "bad")
    f.text(20, 188, "做法二：NPU 自己檢查", "lbl")
    for x, w, t, c in ((20, 160, "寫 START", M), (184, 240, "讀進層紀錄", G), (428, 260, "用讀進來的那一份檢查", G), (692, 328, "用同一份算、寫", G)):
        rect(f, x, 204, w, 40, c, 0.4); f.text(x + w / 2, 229, t, "lbl", "middle")
    f.arrow((560, 262), (560, 248))
    f.text(572, 274, "這時候再改 RAM，已經來不及了", "ok")
    f.text(20, 304, "「檢查的」和「使用的」不是同一份，就會有空隙。英文叫 TOCTOU：time of check to time of use。", "key")
    f.text(20, 328, "做法一還要在核心裡把層紀錄的解析再寫一份，和模型的那一份永遠要保持一樣。", "sm")
    return f


def edges():
    f = Fig(300, "驅動自己試四個位置：剛好貼齊尾端可以；一半在外面、尾端多一個位元組、開頭前面一個位元組都要被拒絕。視窗兩端都算在內")
    f.text(700, 28, "緩衝區 256 KiB = 視窗", "lbl", "middle")
    x0, x1 = 420, 980
    rect(f, x0, 40, x1 - x0, 24, M, 0.3)
    f.line((x0, 40), (x0, 250), dash=True).line((x1, 40), (x1, 250), dash=True)
    w = 130
    for i, (t, x, ok) in enumerate((("貼齊尾端", x1 - w, True), ("一半在外面", x1 - w / 2, False), ("尾端多 1 個位元組", x1 - w + 12, False), ("開頭前面 1 個位元組", x0 - 12, False))):
        y = 80 + i * 42
        f.text(20, y + 20, t, "lbl")
        f.text(200, y + 20, "可以" if ok else "錯誤碼 5", "ok" if ok else "bad")
        rect(f, x, y, w if x + w < 1034 else 1034 - x, 30, OK if ok else BAD, 0.35)
        f.text(x + (32 if x + w > x1 and i == 1 else w / 2), y + 20, "輸出", "lbl", "middle")
    f.text(x0, 268, "DMA_BASE", "mono", "middle").text(x1, 268, "DMA_LIMIT", "mono", "middle")
    f.text(20, 292, "DMA_LIMIT 是「最後一個可以碰的」。寫成「最後的下一個」就會多放行一個位元組，測試抓的就是這種錯。", "key")
    return f


def inclusive():
    f = Fig(210, "為什麼 DMA_LIMIT 是最後一個可以碰的位元組，而不是它的下一個：全部都可以時，下一個是 2 的 32 次方，32 位元的暫存器放不下")
    f.text(20, 28, "想表示「全部都可以」時，兩種寫法", "lbl")
    f.box(20, 48, 480, 66, ("lbl", "結尾 = 最後一個的下一個（C++ 的 end）"), ("mono", "0x1_0000_0000，要 33 個位元"), kind="", center=True, stroke="bad")
    f.box(540, 48, 480, 66, ("lbl", "結尾 = 最後一個"), ("mono", "0xFFFF_FFFF，剛好放得下"), kind="", center=True, stroke="ok")
    f.text(20, 150, "所以重置值就是 0xFFFFFFFF：不知道有這兩個暫存器的舊韌體，一行都不用改。", "key")
    f.text(20, 176, "代價是算長度時要記得加減 1。硬體的規格書兩種都有人用，看到 LIMIT、END、SIZE 一定要查清楚算不算在內。", "sm")
    f.text(20, 200, "檢查時先換成 64 位元再加：0xFFFFFF00 + 512 在 32 位元裡會繞回 0x100，看起來反而合法。", "bad")
    return f


def ripple():
    f = Fig(340, "一次規格修改動到的地方：規格文件、暫存器描述檔、產生的標頭、裝置模型的檢查；模擬器、TLM、RTL 模式、QEMU 共用同一個檢查，所以一起生效；只有 Linux 驅動要多寫兩行")
    f.box(20, 40, 210, 54, ("lbl", "docs/npu-spec.md"), ("sm", "先寫清楚：第 7.5 節"), stroke="key", center=True)
    f.box(20, 130, 210, 54, ("lbl", "spec/npu_regs.toml"), ("sm", "兩個暫存器、版本 1.4"), kind="model", center=True)
    f.box(20, 220, 210, 54, ("lbl", "regs.h"), ("sm", "自動產生"), kind="", center=True)
    f.box(320, 130, 220, 54, ("lbl", "NpuDevice"), ("sm", "啟動時的檢查，多一行"), kind="model", center=True)
    f.arrow((125, 96), (125, 128)).arrow((125, 186), (125, 218)).arrow((232, 236), (318, 176)).arrow((232, 250), (638, 290))
    for i, (a, b) in enumerate((("模擬器", "功能、週期模型"), ("TLM", "LT、AT 兩種匯流排"), ("RTL 模式", "檢查在 C++，RTL 沒動"), ("QEMU 的裝置", "Linux 看到的就是它"))):
        y = 24 + i * 60
        f.box(640, y, 230, 48, ("lbl", a), ("sm", b), kind="guest", center=True)
        f.arrow((542, 157), (638, y + 24))
        f.text(884, y + 30, "不用改", "ok")
    f.box(640, 268, 230, 48, ("lbl", "Linux 驅動"), ("sm", "每次啟動前寫兩個暫存器"), kind="model", center=True)
    f.text(884, 298, "要改", "key")
    f.text(20, 330, "韌體、模型檔、週期數、所有基線都沒有變；只有讀 VERSION 的人看得到差別。", "key")
    return f


def family():
    f = Fig(290, "限制裝置能碰哪裡，由簡到繁：一組起點終點的視窗、分成好幾區的記憶體防火牆、有分頁表的 IOMMU")
    for i, (t, a, b, c, k) in enumerate((
            ("視窗（這一章）", "一段連續的範圍", "兩個暫存器、兩次比較", "資料要放在一起", "model"),
            ("記憶體防火牆", "很多區，每一區分誰能讀寫", "RISC-V 管 CPU 的 PMP 也是這種", "區的數目有限", "guest"),
            ("IOMMU", "裝置有自己的分頁表", "還能換位址：零散的頁看起來連續", "查表要花時間，要有 TLB", "host"))):
        x = 20 + i * 342
        f.box(x, 40, 316, 150, ("lbl", t), ("sm", a), ("sm", b), ("sm", "限制：" + c), kind=k, center=True)
        if i < 2:
            f.arrow((x + 318, 115), (x + 340, 115))
    f.text(20, 28, "簡單、便宜", "sm").text(1020, 28, "靈活、貴", "sm", "end")
    f.text(20, 226, "手機、伺服器裡的顯示卡、網路卡、NPU，前面幾乎都站著一個 IOMMU。", "sm")
    f.text(20, 252, "三種問的是同一個問題：裝置寫記憶體時，不經過 CPU 的分頁表，那誰來擋？", "key")
    return f
