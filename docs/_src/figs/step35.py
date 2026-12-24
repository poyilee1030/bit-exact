"""第 35 章的圖（CLINT、三種中斷、wfi）。"""
from svgkit import Fig


def rect(f, x, y, w, h, color, op=0.45, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def timer():
    f = Fig(300, "mtime 每一步加一。它到達 mtimecmp 的那一步，計時器中斷線拉起，直到軟體把 mtimecmp 設到未來才放開")
    ox, oy = 90, 200
    f.raw(f'<path d="M{ox} {oy} H1000" stroke="var(--line)" fill="none"/>')
    pts = " ".join(f"L{ox + i * 44} {oy - i * 8}" for i in range(1, 21))
    f.raw(f'<path d="M{ox} {oy} {pts}" stroke="var(--c-host)" stroke-width="2" fill="none"/>')
    f.text(20, 190, "mtime", "mono")
    c1, c2 = 7, 17
    f.raw(f'<path d="M{ox} {oy - c1 * 8} H{ox + 10 * 44} V{oy - c2 * 8} H1000" stroke="var(--key)" stroke-width="2" stroke-dasharray="6 4" fill="none"/>')
    f.text(ox + 6, oy - c1 * 8 - 8, "mtimecmp", "key")
    f.text(20, 246, "MTIP", "mono")
    f.raw(f'<path d="M{ox} 250 H{ox + c1 * 44} V226 H{ox + 10 * 44} V250 H{ox + c2 * 44} V226 H1000" stroke="var(--bad)" stroke-width="2" fill="none"/>')
    f.text(ox + c1 * 44 - 4, 90, "到了", "sm", "end").arrow((ox + c1 * 44, 96), (ox + c1 * 44, oy - c1 * 8 - 4))
    f.text(ox + 10 * 44 + 10, 40, "處理程式把它設到未來", "sm").arrow((ox + 10 * 44 + 4, 46), (ox + 10 * 44 + 4, oy - c2 * 8 - 2))
    f.text(20, 286, "沒有「清除中斷」的位元：條件不成立，線就放開。STM32 的 SysTick 做的是同一件事。", "sm")
    return f


def sources():
    f = Fig(300, "三種中斷來源各拉 mip 的一個位元，經過 mie 的同一個位元，再經過總開關 MIE。好幾個一起來時，外部最先，再來軟體，最後計時器")
    rows = (("NPU", "外部", "MEIP", "MEIE", "11", "1"), ("CLINT 的 msip", "軟體", "MSIP", "MSIE", "3", "2"), ("CLINT 的 mtime", "計時器", "MTIP", "MTIE", "7", "3"))
    f.text(100, 22, "來源", "sm", "middle").text(305, 22, "mip（待決）", "sm", "middle").text(465, 22, "mie（致能）", "sm", "middle")
    for i, (src, kind, p, e, code, order) in enumerate(rows):
        y = 36 + i * 74
        f.box(20, y, 180, 54, ("lbl", src), ("sm", kind), kind="tool", center=True)
        f.box(250, y + 8, 110, 38, ("mono", p), kind="model", center=True).box(410, y + 8, 110, 38, ("mono", e), kind="model", center=True)
        f.arrow((200, y + 27), (248, y + 27)).arrow((360, y + 27), (408, y + 27)).arrow((520, y + 27), (598, 137 if i != 1 else y + 27))
        f.text(1000, y + 32, f"mcause {code}", "mono", "end")
        f.text(880, y + 32, f"第 {order} 順位", "sm", "end")
    f.box(600, 106, 150, 62, ("lbl", "MIE"), ("sm", "總開關"), stroke="key", center=True)
    f.text(20, 282, "wfi 只看左邊兩欄（mip & mie），不看 MIE。這一點是後面「不會睡死」的關鍵。", "key")
    return f


def sleep():
    f = Fig(230, "等 NPU 的兩種樣子。以前 wfi 是空指令，核心一直在繞圈；現在真的停住，直到中斷待決")
    f.text(20, 30, "以前：wfi 是空指令", "lbl")
    for i in range(20):
        rect(f, 200 + i * 38, 14, 34, 30, "var(--bad)", 0.35)
        f.text(217 + i * 38, 34, ("wfi", "lw", "beqz")[i % 3], "mono", "middle")
    f.text(20, 90, "現在：真的停住", "lbl")
    f.raw('<rect x="200" y="74" width="718" height="30" rx="4" fill="var(--c-host)" fill-opacity="0.12" stroke="var(--c-host)" stroke-dasharray="4 3"/>')
    f.text(560, 94, "wfi：停在同一條，不退休", "lbl", "middle")
    rect(f, 922, 74, 34, 30, "var(--ok)")
    f.text(939, 94, "醒", "mono", "middle")
    f.text(20, 150, "NPU", "lbl")
    rect(f, 200, 134, 718, 30, "var(--c-guest)")
    f.text(560, 154, "在算（時間照走）", "lbl", "middle")
    f.text(20, 200, "停住的每一步仍然是一步：NPU 走一個週期、mtime 加 1。時間要是跟著停，就沒有人叫得醒它。", "key")
    return f


def race():
    f = Fig(400, "會睡死的等法：中斷剛好落在查完旗標與 wfi 之間，處理程式設了旗標、放開中斷線，接著 wfi 就等不到人。正解是先關中斷再查，待決的中斷留著，wfi 不會停，開中斷之後才進處理程式")

    def lane(y, title, items, cls):
        f.text(20, y - 10, title, cls)
        x = 20
        for w, s, c, op in items:
            rect(f, x, y, w - 4, 40, c, op)
            f.text(x + w / 2 - 2, y + 26, s, "lbl", "middle")
            x += w
        return x
    m, h, bad, ok = "var(--c-model)", "var(--c-guest)", "var(--bad)", "var(--ok)"
    lane(50, "錯的：開著中斷查旗標", ((150, "查旗標：還沒", m, 0.4), (330, "中斷：設旗標、放開中斷線", h, 0.45), (500, "wfi：再也沒有中斷，永遠睡下去", bad, 0.45)), "bad")
    f.arrow((170, 132), (170, 94)).text(180, 126, "時間到了，剛好在這裡", "key")
    lane(210, "對的：先關中斷", ((110, "關中斷", m, 0.25), (150, "查旗標：還沒", m, 0.4), (210, "wfi：已經待決，不停", ok, 0.4), (110, "開中斷", m, 0.25), (210, "中斷：設旗標", h, 0.45), (190, "再查：好了", ok, 0.4)), "ok")
    f.arrow((278, 292), (278, 254)).text(288, 286, "一樣剛好在這裡：先記著（MTIP = 1），不進來", "key")
    f.text(20, 340, "關中斷不會漏掉中斷，只是延後：線是位準，沒有人處理就一直拉著。", "sm")
    f.text(20, 368, "wfi 不看 MIE，所以關著中斷也叫得醒。規格特地這樣定，就是為了這個寫法。", "key")
    return f


def halves():
    f = Fig(230, "RV32 寫 64 位元的 mtimecmp 要分兩次。先寫低半會短暫變成一個早就過去的時間，多一次假的中斷。先把高半設成最大就不會")
    f.text(20, 24, "現在 mtime = 0_FFFFFF00，要把 mtimecmp 從 0_FFFFFFF0 改成 1_00000010", "lbl")
    f.grid(20, 40, [["0_FFFFFFF0", "0_00000010", "1_00000010"]], cw=210, ch=36, cols=["原本", "先寫低半", "再寫高半"], names=["直接寫"], name_w=120, bad={(0, 1)})
    f.text(784, 82, "中間那一刻早就過了", "bad").text(784, 102, "多一次假的中斷", "bad")
    f.grid(20, 122, [["FFFFFFFF_FFFFFFF0", "FFFFFFFF_00000010", "1_00000010"]], cw=210, ch=36, cols=["先把高半寫成最大", "寫低半", "寫高半"], names=["安全的順序"], name_w=120, ok={(0, 1)})
    f.text(20, 216, "關著中斷做也可以：中間那一刻線會拉起，但是寫完就放開，不會進 trap。", "sm")
    return f
