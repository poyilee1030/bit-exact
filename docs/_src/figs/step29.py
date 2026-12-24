"""第 29 章的圖（NPU 的隨機測試、斷言、RTL 覆蓋率）。數字來自 scripts/rtl_coverage.sh 與 docs/examples/step29/mutate.sh。"""
from svgkit import Fig


def rect(f, x, y, w, h, color, op=0.6):
    f.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="3" fill="{color}" opacity="{op}"/>')


def parts():
    f = Fig(350, "這一章加的三樣東西。隨機層產生器從一個種子決定一層，三個模型都跑，答案要相同。斷言掛在 RTL 上，每個週期檢查規矩。覆蓋率掛在 RTL 上，記哪些情況發生過")
    f.box(20, 120, 180, 84, ("lbl", "隨機的一層（新）"), ("sm", "種子 → 形狀、數值、"), ("sm", "放在哪裡、記憶體快慢"), kind="host", center=True, stroke="key")
    f.box(290, 20, 240, 64, ("lbl", "功能模型"), ("sm", "只管答案（Phase 3）"), kind="model", center=True)
    f.box(290, 104, 240, 64, ("lbl", "架構模型"), ("sm", "答案和週期（Phase 4）"), kind="model", center=True)
    f.box(290, 190, 240, 140, ("lbl", "RTL"), ("sm", ""), ("sm", ""), ("sm", ""), ("sm", ""), kind="npu", center=True)
    f.box(306, 232, 208, 38, ("sm", "斷言（新）：守規矩嗎？"), kind="tool", center=True, stroke="key")
    f.box(306, 280, 208, 38, ("sm", "覆蓋率（新）：哪裡沒動過？"), kind="tool", center=True, stroke="key")
    for y in (52, 136, 250):
        f.arrow((200, 162), (245, 162), (245, y), (288, y))
    f.box(640, 96, 380, 84, ("lbl", "三個都相同"), ("sm", "輸出、累加值、overflow；"), ("sm", "架構模型與 RTL 再比週期數、搬了幾個位元組"), kind="ref", center=True)
    for y in (52, 136, 210):
        f.arrow((530, y), (585, y), (585, 138), (638, 138))
    f.text(560, 256, "違規的那個週期就叫，不等答案出來", "sm").arrow((516, 251), (552, 251))
    f.text(560, 304, "跑完 1000 層再看報告", "sm").arrow((516, 299), (552, 299))
    return f


def wave(f, x, y, bits, cw=44, name="", color="var(--text)"):
    h, pts = 18, []
    for i, b in enumerate(bits):
        top = y if b else y + h
        pts += [(x + i * cw, top), (x + (i + 1) * cw, top)]
    d = "M" + " L".join(f"{a:g} {b:g}" for a, b in pts)
    f.raw(f'<path d="{d}" fill="none" stroke="{color}" stroke-width="2"/>')
    if name:
        f.text(x - 12, y + 14, name, "mono", "end")


def implication():
    f = Fig(330, "兩種寫法。a |-> b 看同一個週期，a |=> b 看下一個週期。左邊的 start 之後 busy 立刻舉起來，成立；右邊晚了一個週期，在 start 的下一個週期違規")
    for i, c in enumerate(range(7)):
        f.text(150 + i * 44 + 22, 24, str(c), "sm", "middle").text(680 + i * 44 + 22, 24, str(c), "sm", "middle")
    f.text(20, 24, "週期", "sm")
    wave(f, 150, 40, [0, 1, 0, 0, 0, 0, 0], name="start")
    wave(f, 150, 76, [0, 0, 1, 1, 1, 1, 0], name="busy")
    wave(f, 680, 40, [0, 1, 0, 0, 0, 0, 0], name="start")
    wave(f, 680, 76, [0, 0, 0, 1, 1, 1, 0], name="busy")
    f.arrow((216, 62), (258, 74)).arrow((746, 62), (788, 88))
    f.text(150, 124, "週期 1 有 start → 週期 2 有 busy：成立", "ok")
    f.text(680, 124, "週期 2 沒有 busy：在週期 2 叫", "bad")
    f.grid(20, 150, [["start |=> busy", "start 成立的下一個週期，busy 要成立"], ["done |-> busy", "同一個週期：done 成立時，busy 也要成立"],
                     ["!loading ##1 loading |-> loading[*8]", "從沒有到有，然後連續 8 個週期都有"], ["req && !ack |=> $stable(addr)", "還沒被接受，下一個週期位址不能變"]],
           cw=490, ch=34, cols=["斷言（SystemVerilog Assertions，SVA）", "念成中文"])
    return f


def bound():
    f = Fig(290, "bind 把檢查模組掛進 gemm_ctrl 裡面，接在同名的訊號上。gemm_ctrl.sv 這個檔案一個字都沒改；編譯時沒有給 bind 檔就沒有檢查模組")
    f.box(20, 30, 460, 220, ("lbl", ""), kind="npu")
    f.text(40, 56, "gemm_ctrl（rtl/gemm_ctrl.sv，一個字都沒改）", "lbl")
    f.box(40, 78, 150, 150, ("sm", "狀態機"), ("mono", "loading"), ("mono", "streaming"), ("mono", "requant"), ("mono", "cnt"), kind="npu", center=True)
    f.box(290, 78, 170, 150, ("lbl", "u_sva"), ("sm", "只看，不驅動"), kind="tool", center=True, stroke="key")
    for y in (124, 144, 164, 184):
        f.arrow((190, y), (288, y))
    f.box(560, 30, 460, 96, ("lbl", "掛上去的那一行"), ("mono", "bind gemm_ctrl gemm_ctrl_sva #(.N(N)) u_sva (.*);"), ("sm", "每一個 gemm_ctrl 裡面，都放一個 gemm_ctrl_sva；同名的線接起來"), kind="tool")
    f.box(560, 146, 460, 104, ("lbl", "為什麼不直接寫在 gemm_ctrl.sv 裡"), ("sm", "設計和檢查分開寫，也可以是不同的人寫。"), ("sm", "同一個設計交去合成（變成電路）時，不帶檢查。"), kind="ref")
    f.text(20, 278, "像在別人的類別外面加一個 friend 觀察者：看得到裡面的成員，但不能改。", "sm")
    return f


CASES = [("排空少等一個週期", 163, 493), ("計數器多數一個", 150, 514), ("輸出沒有擋超出 M 的行", 164, 500), ("DMA 沒等回應，位址就往前", 7, None)]


def earlier():
    f = Fig(360, "同一層、同一個錯，斷言和最後的比對各在第幾個週期發現。排空少等一個週期：斷言 163，比對 493。計數器多數一個：150 對 514。輸出沒擋：164 對 500。"
                 "DMA 沒等回應：斷言第 7 個週期，比對要等到跑過頭才停。另外三個錯斷言沒有叫，只有比對抓到")
    x0, w = 270, 640
    s = w / 560
    f.text(x0, 24, "週期 0（這一層開始）", "sm").text(x0 + w, 24, "做完才比答案", "sm", "end")
    for i, (name, a, d) in enumerate(CASES):
        y = 42 + i * 40
        f.text(20, y + 18, name, "sm")
        rect(f, x0, y, (d or 560) * s, 26, "var(--c-ref)", 0.35)
        rect(f, x0, y, a * s, 26, "var(--c-tool)", 0.9)
        f.text(x0 + a * s + 8, y + 18, f"斷言 {a}", "key")
        f.text(x0 + (d or 560) * s + 8, y + 18, f"比對 {d}" if d else "不會停，過期限", "sm")
    f.box(20, 216, 490, 124, ("lbl", "斷言抓得到"), ("sm", "時間與規矩的錯：少等、多數、搶先、寫到不該寫的地方。"), ("sm", "而且說得出是哪一條規矩、在哪個模組。"), kind="tool")
    f.box(530, 216, 490, 124, ("lbl", "斷言沒有叫，靠比對抓到"), ("sm", "DMA 少搬最後一筆：沒有人寫「要搬滿」這條規矩。"), ("sm", "部分和少 1 個位元、平均沒有四捨五入：數值的錯。"), ("sm", "斷言只知道你寫下來的事。"), kind="ref")
    return f


def false_alarm():
    f = Fig(300, "誤報的例子。做到一半被重置，stage 從 4 變成 0。重置放開後的第一個週期，$changed 拿現在的 0 和重置前的 4 比，以為階段跳了。改成每個週期都往下一個週期看，重置會把還在等的檢查取消")
    f.grid(20, 20, [["4", "4", "0", "0", "0", "1"], ["1", "0", "0", "1", "1", "1"]], cw=110, ch=36, cols=["週期 7", "8", "9", "10", "11", "12"], names=["stage", "rst_n"],
           name_w=80, dim={(0, 1), (0, 2), (1, 1), (1, 2)}, hot={(0, 3)})
    f.text(810, 62, "週期 8、9 重置：", "sm").text(810, 82, "disable iff 不檢查", "sm")
    f.box(20, 150, 490, 130, ("lbl", "原本：$changed(stage) |-> …"), ("sm", "週期 10 重新開始檢查，$changed 拿「上一次」的值比：4。"), ("sm", "4 → 0，以為跳了階段。"), ("bad", "設計沒有錯，斷言叫了"), kind="tool")
    f.box(530, 150, 490, 130, ("lbl", "改成：1 |=> $stable(stage) || …"), ("sm", "每個週期開始一次檢查，等下一個週期看結果。"), ("sm", "中間遇到重置，這一次就整個取消。"), ("ok", "重置不再誤報；真的跳階段照樣叫"), kind="tool")
    return f


KM = [[48, 43, 8, 11, 11, 18, 7, 41], [8, 15, 2, 3, 7, 1, 1, 4], [12, 22, 7, 5, 6, 8, 2, 20], [5, 8, 2, 4, 1, 5, 1, 8],
      [20, 47, 6, 7, 5, 6, 4, 13], [10, 13, 3, 8, 3, 3, 5, 5], [7, 16, 6, 4, 2, 5, 1, 19], [7, 11, 3, 2, 3, 3, 4, 3]]
assert sum(map(sum, KM)) == 598


def cross():
    f = Fig(420, "K 除以 8 的餘數和 M 除以 8 的餘數，8 乘 8 共 64 種組合，每一格是 1000 層裡發生幾次。最多 48 次，最少 1 次，沒有 0")
    x0, y0, cw, ch = 130, 52, 60, 38
    f.text(x0 + 4 * cw, 20, "最後一塊 M 剩幾行（M 除以 8 的餘數）", "sm", "middle")
    f.text(20, y0 + 4 * ch - 8, "最後一塊", "sm").text(20, y0 + 4 * ch + 10, "K 剩幾列", "sm")
    for j in range(8):
        f.text(x0 + j * cw + cw / 2, y0 - 10, str(j), "mono", "middle")
    for i, row in enumerate(KM):
        f.text(x0 - 16, y0 + i * ch + 24, str(i), "mono", "middle")
        for j, v in enumerate(row):
            rect(f, x0 + j * cw + 2, y0 + i * ch + 2, cw - 4, ch - 4, "var(--c-npu)", 0.12 + 0.5 * min(v, 48) / 48)
            f.text(x0 + j * cw + cw / 2, y0 + i * ch + 24, str(v), "mono", "middle")
    f.box(660, 52, 360, 118, ("lbl", "交叉（cross）"), ("sm", "兩個問題各有 8 種答案，組合起來是 64 格。"), ("sm", "餘數 0：剛好滿；1、7：差一個就滿或剛多一個。"), ("sm", "這幾種最容易錯，產生器特別加重。"), kind="tool")
    f.box(660, 186, 360, 118, ("lbl", "先問有沒有意義"), ("sm", "三個 8 種答案交叉是 512 格，1000 層填不滿。"), ("sm", "填不滿的格子多半沒有人在乎。"), ("sm", "這裡只交叉「最後一塊的形狀」。"), kind="ref")
    f.text(20, 388, "1000 層裡有乘加的 598 層。產生器第一版有 2 格是 0，之後讓全連接的 K、M 一半平均分布。", "sm")
    return f


# (訊號, 位元數, 第一版沒動過的位元, 現在沒動過的位元)；位元由高到低畫
BITS = [("act_max", 8, set(range(8)), set()), ("mem_addr", 32, set(range(16, 32)), set()), ("in_h", 11, {4, *range(6, 11)}, set()),
        ("stride_h", 14, set(range(2, 14)), {11, 12, 13}), ("dim_k", 14, {13}, {13}), ("k_base", 14, {0, 1, 2, 13}, {0, 1, 2, 13})]


def toggles():
    f = Fig(420, "每個訊號的每個位元有沒有動過。產生器第一版：act_max 8 個位元全部沒動過、mem_addr 高 16 個位元沒動過、in_h 高位元沒動過。"
                 "補了約束之後，剩下的都有理由：stride_h 最高 3 個位元用不到、dim_k 的第 13 個位元到不了、k_base 的低 3 個位元永遠是 0")
    for x, t in ((130, "產生器第一版"), (590, "補了約束之後")):
        f.text(x, 24, t, "lbl")
    cw = 13
    for i, (name, n, before, after) in enumerate(BITS):
        y = 44 + i * 44
        f.text(20, y + 17, name, "mono")
        for x, miss in ((130, before), (590, after)):
            for b in range(n):
                bx = x + (n - 1 - b) * cw
                if b in miss:
                    rect(f, bx, y, cw - 2, 24, "var(--bad)", 0.75)
                else:
                    rect(f, bx, y, cw - 2, 24, "var(--ok)", 0.3)
    rect(f, 130, 318, 11, 16, "var(--ok)", 0.3)
    f.text(148, 331, "0 → 1 和 1 → 0 都發生過", "sm")
    rect(f, 340, 318, 11, 16, "var(--bad)", 0.75)
    f.text(358, 331, "至少一個方向從沒發生過（左邊是高位元）", "sm")
    f.text(20, 366, "act_max 全紅：1000 層的啟用函數上限都是 127。RTL 就算把 act_max 寫死成 127，三個模型也會「全部相同」。", "key")
    f.text(20, 392, "stride_h 右邊剩 3 個：stride 最多 1024，11 個位元就夠，宣告成 14 個是留太多，多的 3 條線從來沒用到。", "sm")
    return f


WHY = [("寬度留得比需要的多", 238, "stride 最多 1024 卻有 14 個位元", "var(--c-host)"), ("數值到不了", 234, "K 最多 8180，第 13 個位元不會是 1", "var(--c-ref)"),
       ("常數或固定的編號", 140, "第 i 個位元組的位址 = 起點 + i", "var(--c-model)"), ("對齊", 134, "k_base 每次加 8，低 3 個位元是 0", "var(--c-npu)")]
assert sum(n for _, n, *_ in WHY) == 746


def reasons():
    f = Fig(300, "21058 個翻轉點，20312 個都發生過，剩下 746 個分四種理由：寬度留得比需要的多 238、數值到不了 234、常數或固定的編號 140、對齊 134")
    f.text(20, 24, "翻轉：21058 個點，發生過 20312 個，剩 746 個，每一個都說得出為什麼", "lbl")
    x = 20
    for _, n, _, c in WHY:
        w = n / 746 * 1000
        rect(f, x, 40, w - 3, 34, c, 0.6)
        f.text(x + w / 2, 62, str(n), "mono", "middle")
        x += w
    for i, (name, n, eg, c) in enumerate(WHY):
        y = 96 + i * 32
        rect(f, 20, y, 16, 16, c, 0.6)
        f.text(48, y + 13, name, "sm").text(260, y + 13, f"例如：{eg}", "sm")
    f.box(20, 232, 1000, 56, ("sm", "對帳是雙向的：沒發生、又沒有理由 → 紅；理由說不會發生、卻發生了 → 也紅。所以理由不會放到過期。"), kind="tool", center=True, stroke="key")
    return f
