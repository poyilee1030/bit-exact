"""第 41 章的圖（NPU、CLINT、quantum）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def platform():
    f = Fig(330, "整個平台：CpuTlm 與 NpuTlm 都能對匯流排發起交易；匯流排後面是 RAM、console、tohost、NPU 的暫存器、CLINT。NPU 與 CLINT 各有中斷線直接接到 CpuTlm")
    f.box(40, 60, 170, 60, ("lbl", "CpuTlm"), ("sm", "發起交易"), center=True)
    f.box(40, 200, 170, 60, ("lbl", "NpuTlm"), ("sm", "也發起（DMA）"), stroke="key", center=True)
    f.box(330, 60, 120, 200, ("lbl", "BusTlm"), center=True)
    f.arrow((212, 90), (328, 90)).text(270, 80, "讀、寫", "sm", "middle")
    f.arrow((212, 230), (328, 230)).text(270, 220, "搬資料", "key", "middle")
    for i, (n, new) in enumerate((("RAM（兩塊）、tohost", 0), ("console", 0), ("CLINT", 1), ("NPU 的暫存器", 1))):
        y = 44 + i * 58
        f.box(580, y, 220, 44, ("lbl", n), stroke="key" if new else None, center=True)
        f.arrow((452, y + 22), (578, y + 22))
    f.raw(f'<path d="M802 182 H900 V26 H125 V56" fill="none" stroke="{H}" stroke-width="2"/>')
    f.raw(f'<path d="M802 240 H930 V14 H105 V56" fill="none" stroke="{H}" stroke-width="2"/>')
    f.text(940, 120, "中斷線", "lbl").text(940, 140, "sc_signal", "mono")
    f.text(20, 296, "NpuTlm 同時是兩種角色：核心寫它的暫存器時，它是回應的人；搬資料時，它是發起的人。", "key")
    f.text(20, 320, "圖上 NpuTlm 畫了兩次（左下、右下），是同一個模組。中斷線不經過匯流排。", "sm")
    return f


def event():
    f = Fig(300, "一張圖的 7 層共 2453 個週期。原本：每一步問一次做完了沒有，問 2453 次。現在：每一層啟動時排一個事件，時間到了才被叫一次，共 7 次")
    f.text(20, 40, "原本", "lbl").text(20, 60, "tick()", "mono")
    for i in range(46):
        rect(f, 110 + i * 19, 28, 14, 34, M if i < 45 else K, 0.45)
    f.text(110, 88, "每一步都叫一次：做完了嗎？還沒。做完了嗎？還沒 …… 一張圖（7 層）問 2453 次", "sm")
    f.text(20, 140, "現在", "lbl").text(20, 160, "notify()", "mono")
    f.raw(f'<path d="M110 146 H980" stroke="var(--line)" stroke-dasharray="4 3"/>')
    rect(f, 110, 128, 14, 34, G, 0.6)
    rect(f, 965, 128, 14, 34, K, 0.6)
    f.text(110, 186, "啟動一層：排一個事件", "sm").text(980, 186, "時間到：做完，寫出結果", "sm", "end")
    f.raw(f'<path d="M126 130 C 350 100, 750 100, 963 130" fill="none" stroke="{G}" stroke-width="2"/>').text(545, 124, "中間不用叫它；一張圖 7 次", "key", "middle")
    f.text(20, 232, "做得到，是因為啟動的那一刻就知道要算幾個週期（規格第 10 節的公式）。計時器也一樣：響的時刻算得出來。", "lbl")
    f.text(20, 262, "核心停在 wfi 時更省：沒有人有事，時間直接跳到下一個事件。", "key")
    f.text(20, 286, "RTL 的 NPU 例外：它真的要一個時脈一個時脈走，所以每次只排下一個時脈。", "sm")
    return f


def half():
    f = Fig(290, "核心在每個週期的開頭走一步；裝置的事件排在兩步的正中間。所以裝置改變中斷線一定在下一步之前，兩邊不會在同一個時刻動作")
    x0, w = 130, 200
    f.raw(f'<path d="M{x0 - 20} 90 H{x0 + 4 * w + 40}" stroke="var(--line)" stroke-width="2"/>')
    for i in range(5):
        x = x0 + i * w
        f.raw(f'<path d="M{x} 82 V98" stroke="var(--text)"/>').text(x, 122, f"{i * 10} ns", "sm", "middle")
        rect(f, x - 26, 40, 52, 30, M, 0.45)
        f.text(x, 60, f"第 {i} 步", "lbl", "middle")
    f.text(20, 60, "核心", "lbl").text(20, 170, "裝置", "lbl")
    for i in (0, 1, 2, 3):
        x = x0 + (i + 0.5) * w
        hot = i == 2
        rect(f, x - 30, 150, 60, 30, K if hot else "var(--line)", 0.5 if hot else 0.25)
        f.raw(f'<path d="M{x} 92 V148" stroke="{K if hot else "var(--line)"}" stroke-dasharray="3 3"/>')
        if hot:
            f.text(x, 170, "做完了", "lbl", "middle")
    f.text(x0 + 2.5 * w, 204, "25 ns", "key", "middle")
    f.text(20, 240, "同一個時刻有兩個程序要跑，SystemC 不保證誰先。與其去猜，不如讓它們永遠不撞在一起：裝置一律排在半格。", "key")
    f.text(20, 268, "第 3 步一定看得到「做完了」，第 2 步一定看不到。和原本「每一步之後叫一次 tick()」的意思相同。", "sm")
    return f


def quantum():
    f = Fig(330, "上：每一步都對時，中斷線拉起後下一步就看到。下：一次先走 8 步才對時，中斷線在第 3 步拉起，核心要到對時的時候才看到，晚了 5 步")
    x0, w = 150, 52
    for r, (name, sub, q) in enumerate((("每步對時", "Q = 1", 1), ("每 8 步對時", "Q = 8", 8))):
        y = 40 + r * 130
        f.text(20, y + 18, name, "lbl").text(20, y + 38, sub, "mono")
        seen = 3 if q == 1 else 8
        for i in range(16):
            irq = i >= seen
            rect(f, x0 + i * w, y, w - 5, 32, H if irq else M, 0.5)
            f.text(x0 + i * w + (w - 5) / 2, y + 21, str(i), "lbl", "middle")
        for i in range(0, 17, q):
            f.raw(f'<path d="M{x0 + i * w - 2.5} {y - 8} V{y + 40}" stroke="{G}" stroke-width="2"/>')
        x = x0 + 2.5 * w
        f.raw(f'<path d="M{x} {y + 66} V{y + 36}" stroke="{K}" stroke-width="2"/>').text(x, y + 80, "中斷線拉起", "key", "middle")
        f.text(x0 + seen * w + 4, y + 60, "← 從這裡開始處理中斷" if q == 1 else "← 對時才看到，晚了 5 步", "sm")
    f.text(20, 292, "紫線是對時：核心停下來，讓模擬的時間追上。換人很貴，所以少換幾次就快很多。", "lbl")
    f.text(20, 318, "代價有上限：中斷最多晚 Q 步。答案不會錯，因為正確的程式本來就不能假設中斷什麼時候來。", "key")
    return f


def poll():
    f = Fig(270, "核心跑在前面 300 步時讀 NPU 的狀態。不對時的話，讀到的是 300 步之前的舊狀態。NpuTlm 先等到核心說的那個時間，再回答，所以讀到的是對的")
    f.text(20, 30, "核心跑在前面 300 步的時候，讀 STATUS：", "lbl")
    f.box(40, 50, 300, 60, ("lbl", "核心：第 1300 步"), ("mono", "read STATUS, delay = 300 步"), center=True)
    f.box(620, 50, 360, 60, ("lbl", "NPU：還停在第 1000 步"), ("sm", "第 1200 步才會做完"), center=True)
    f.arrow((342, 80), (618, 80))
    f.box(40, 140, 440, 56, ("lbl", "直接回答：「還在忙」"), ("sm", "錯：第 1300 步早就做完了"), stroke="bad", center=True)
    f.box(540, 140, 440, 56, ("lbl", "先 wait(300 步)，再回答：「做完了」"), ("sm", "等的時候，第 1200 步的事件發生了"), stroke="ok", center=True)
    f.text(20, 230, "讀寫 NPU 與 CLINT 的暫存器都先對時；RAM 不用，因為 RAM 的內容不會自己隨時間改變。", "key")
    f.text(20, 256, "所以輪詢永遠準，Q 只影響「被動等中斷」的那一種。", "sm")
    return f


def table():
    f = Fig(300, "對時間隔 1、10、100、1000 步：速度 6.7、20.4、26.6、27.6 MIPS；中斷平均晚 9.7、11.3、69.8、625.3 步。原本的模擬器是 50 MIPS")
    rows = ((1, 6.7, 9.7), (10, 20.4, 11.3), (100, 26.6, 69.8), (1000, 27.6, 625.3))
    f.text(150, 26, "速度（MIPS）", "lbl").text(620, 26, "中斷平均晚幾步", "lbl")
    for i, (q, mips, lat) in enumerate(rows):
        y = 40 + i * 46
        f.text(20, y + 22, f"Q = {q}", "mono")
        rect(f, 150, y, mips * 12, 30, M, 0.5)
        f.text(158 + mips * 12, y + 20, f"{mips}", "sm")
        rect(f, 620, y, max(lat * 0.5, 3), 30, H, 0.5)
        f.text(630 + lat * 0.5, y + 20, f"{lat}", "sm")
    f.text(20, 246, "Q 從 1 到 100，快了 4 倍；再往上幾乎沒有好處，中斷卻一路變晚。這裡會選 100。", "key")
    f.text(20, 272, "FreeRTOS 上的 100 張推論；原本的模擬器是 50 MIPS。Q = 1 也有 9.7 步，因為韌體有時候關著中斷。", "sm")
    return f
