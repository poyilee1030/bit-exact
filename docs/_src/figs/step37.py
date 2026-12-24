"""第 37 章的圖（FreeRTOS 移植）。"""
from svgkit import Fig

S, R, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)"

# 執行紀錄裡 pxCurrentTCB 每次改變的時間（步）：從第一次清空佇列開始。x = 閒置。
SEGMENTS = ((84064, "R"), (84927, "S"), (85904, "R"), (86767, "S"), (87744, "R"), (88243, "S"), (88923, "x"), (99205, "R"),
            (100097, "S"), (101072, "R"), (101933, "S"), (102908, "R"), (103404, "S"), (104087, "x"), (119201, "R"))
TICKS = (89201, 99201, 109201, 119201)


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="3" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def layers():
    f = Fig(300, "三層：應用程式用任務與佇列的函式；核心是和 CPU 無關的 C 程式，原封不動；移植層只有兩個檔案，才知道 RISC-V 和 CLINT")
    f.box(20, 20, 640, 56, ("lbl", "自己寫：rtos_queue.c"), ("sm", "建立工作、送進佇列、睡幾個 tick"), stroke="c-model", center=True)
    f.box(20, 92, 640, 56, ("lbl", "核心，原封不動：tasks.c、queue.c、list.c、heap_4.c"), ("sm", "該換誰跑？佇列滿了誰要睡？和哪一種 CPU 無關"), center=True)
    f.box(20, 164, 640, 56, ("lbl", "移植層，原封不動：portASM.S、port.c"), ("sm", "存、換、還原；設計時器"), center=True)
    f.box(20, 236, 640, 44, ("lbl", "本模擬器：核心、CLINT"), kind="tool", center=True)
    f.box(720, 92, 300, 56, ("lbl", "自己寫：FreeRTOSConfig.h"), ("sm", "計時器在哪、tick 多久一次"), stroke="c-model", center=True)
    f.box(720, 164, 300, 56, ("lbl", "自己寫：rtos_main.c"), ("sm", "啟動、出錯時要做什麼"), stroke="c-model", center=True)
    f.arrow((718, 120), (662, 120)).arrow((718, 192), (662, 192))
    return f


def sides():
    f = Fig(400, "第 36 章的 switch.S 和 FreeRTOS 的 portASM.S 逐段對照：存、選下一個、換 sp、還原，都一樣。差別在中斷有自己的堆疊、多存一個關中斷的層數、不存 gp 和 tp")
    f.text(210, 22, "第 36 章：switch.S", "lbl", "middle").text(680, 22, "FreeRTOS：portASM.S", "lbl", "middle")
    rows = (("存到工作的堆疊", "30 個暫存器", "28 個暫存器，加上關中斷的層數", "1"),
            ("mepc、mstatus", "存", "存；ecall 的話 mepc 先加 4", "1"),
            ("換堆疊", "繼續用工作的堆疊", "換到中斷專用的堆疊", "1"),
            ("誰叫的？", "mcause：計時器、軟體中斷", "mcause：計時器、ecall，其他轉給你", ""),
            ("選下一個", "sched_switch（C）", "vTaskSwitchContext（C）", ""),
            ("換工作", "mv sp, a0", "sp ← pxCurrentTCB 的第一格", ""),
            ("還原，mret", "反過來做一次", "反過來做一次", ""))
    for i, (what, a, b, diff) in enumerate(rows):
        y = 36 + i * 46
        f.box(130, y, 300, 38, ("sm", a), kind="model", center=True)
        f.box(490, y, 380, 38, ("sm", b), stroke="key" if diff else None, center=True)
        f.text(20, y + 24, what, "sm")
        f.arrow((432, y + 19), (488, y + 19))
        if diff:
            f.text(882, y + 24, "不同", "key")
    f.text(20, 384, "gp、tp 整支程式都不變，所以不存。中斷有自己的堆疊，工作的堆疊就不用替中斷的 C 函式留位置。", "sm")
    return f


def timeline():
    f = Fig(290, "實際的執行紀錄：前面約 5000 步兩個工作來回換手，之後都在睡，核心停在 wfi，直到 tick 叫醒收的人")
    t0, t1, x0 = 84000, 121000, 110

    def px(t):
        return x0 + (t - t0) * 900 / (t1 - t0)
    for y, name in ((50, "收的人"), (100, "送的人"), (150, "閒置（wfi）")):
        f.text(20, y + 21, name, "lbl")
    for i, (t, who) in enumerate(SEGMENTS):
        end = SEGMENTS[i + 1][0] if i + 1 < len(SEGMENTS) else t1
        rect(f, px(t), {"R": 50, "S": 100, "x": 150}[who], px(min(end, t1)) - px(t), 32, {"R": R, "S": S, "x": "var(--line)"}[who], 0.5)
    for t in TICKS:
        f.raw(f'<path d="M{px(t):.1f} 34 V190" stroke="var(--key)" stroke-dasharray="4 3"/>')
        f.text(px(t), 26, "tick", "key", "middle")
    f.text(20, 226, "送的人碰到「滿」、收的人碰到「空」，就讓出 CPU。沒有人在繞圈等。", "lbl")
    f.text(20, 254, "收的人說要睡 2 個 tick：第一條虛線不醒，第二條才醒。", "sm")
    f.text(20, 278, "一個 tick 是 10000 步。這一段大部分的時間核心都停著。", "sm")
    return f


def queue():
    f = Fig(330, "佇列滿了：送的人從就緒變成睡著，掛在佇列的等待名單上；收的人拿走一個，就把他叫醒")

    def cells(y, vals):
        for i, v in enumerate(vals):
            f.box(330 + i * 74, y, 70, 40, ("mono", v), stroke="ok" if v else None, center=True)
    f.text(20, 28, "① 佇列滿了，還要送 5", "lbl")
    cells(40, ("1", "2", "3", "4"))
    f.box(20, 40, 180, 40, ("lbl", "送的人"), stroke="c-model", center=True)
    f.arrow((202, 60), (326, 60)).text(264, 52, "放不下", "bad", "middle")
    f.text(650, 65, "→ 睡著，掛在佇列的等待名單", "key")
    f.text(20, 128, "② 收的人拿走 1", "lbl")
    cells(140, ("2", "3", "4", ""))
    f.box(800, 140, 180, 40, ("lbl", "收的人"), stroke="c-guest", center=True)
    f.arrow((628, 160), (796, 160)).text(712, 152, "1", "key", "middle")
    f.text(20, 228, "③ 有空位了：把名單上的人叫醒", "lbl")
    cells(240, ("2", "3", "4", "5"))
    f.box(20, 240, 180, 40, ("lbl", "送的人"), stroke="c-model", center=True)
    f.arrow((202, 260), (326, 260)).text(264, 252, "5", "ok", "middle")
    f.text(20, 316, "睡著的工作不在「可以跑」的名單上，排程器根本不會看到它：等的時候不花任何指令。", "key")
    return f


def overflow():
    f = Fig(270, "堆疊往下長，用爆了就寫進下面那一塊記憶體。FreeRTOS 在最底下放 16 個位元組的記號，換出去的時候看有沒有變")
    f.text(20, 26, "堆積裡，先配置的在低位址", "lbl")
    rect(f, 20, 60, 200, 60, K, 0.35)
    f.text(120, 95, "佇列", "lbl", "middle")
    rect(f, 224, 60, 90, 60, "var(--key)", 0.45)
    f.text(269, 95, "記號", "lbl", "middle")
    rect(f, 318, 60, 500, 60, S, 0.35)
    f.text(568, 95, "送的人的堆疊：512 位元組", "lbl", "middle")
    f.arrow((818, 146), (130, 146)).text(480, 168, "用超過了，一路往下寫", "bad", "middle")
    f.text(830, 95, "← 從這裡開始用", "sm")
    f.text(20, 210, "換出去的時候才檢查，所以記號壞掉時，佇列也已經壞了。", "key")
    f.text(20, 240, "它幫你找到原因，不能防止發生：看到訊息，就把那個工作的堆疊加大。", "sm")
    return f
