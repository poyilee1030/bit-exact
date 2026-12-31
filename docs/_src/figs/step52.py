"""第 52 章的圖（一般程式跑完小 CNN）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"
OK, BAD, MUTED = "var(--ok)", "var(--bad)", "var(--muted)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def block(f, x, y, w, h, color, text, op=0.4, cls="lbl", dash=False):
    rect(f, x, y, w, h, color, op, dash)
    f.text(x + w / 2, y + h / 2 + 5, text, cls, "middle")


def stack():
    f = Fig(350, "從程式到 NPU 一共五層，每一層只認得自己該認得的：bxnpu_run 認得 CNN，NpuSession 認得一層，核心認得系統呼叫，驅動認得暫存器，NPU 認得層紀錄")
    rows = (
        ("bxnpu_run", "七層怎麼接、影像、預測", "不知道 ioctl", H),
        ("NpuSession", "開檔、對應、送出一層、錯誤變成例外", "不知道 CNN", H),
        ("Linux 核心", "檔案、記憶體、排程", "不知道 NPU", MUTED),
        ("bitexact_npu.ko", "暫存器、中斷、排隊", "不知道層紀錄裡寫什麼", M),
        ("NPU（QEMU 裡的模型）", "層紀錄、數值、週期", "不知道有 Linux", G),
    )
    f.text(420, 26, "它負責什麼", "sm", "middle").text(850, 26, "它不必知道什麼", "sm", "middle")
    for i, (a, b, c, k) in enumerate(rows):
        y = 38 + i * 56 + (18 if i >= 2 else 0) + (0 if i < 4 else 0)
        block(f, 20, y, 220, 42, k, a, 0.35 if k != MUTED else 0.12)
        f.text(262, y + 26, b, "sm")
        f.text(700, y + 26, c, "sm")
        if i < 4:
            f.arrow((130, y + 43), (130, y + (55 if i != 1 else 73)))
    f.line((20, 160), (1020, 160), dash=True)
    f.text(1020, 152, "一般程式", "sm", "end").text(1020, 176, "核心與硬體", "sm", "end")
    return f


def pingpong():
    f = Fig(330, "緩衝區的分法：前面放全部的層紀錄，只載入一次；後面兩塊輪流當輸入與輸出，第 k 層的輸出直接就是第 k+1 層的輸入")
    f.text(20, 28, "緩衝區", "lbl")
    x = 20
    for i, w in enumerate((92, 40, 84, 24, 130, 40, 116)):
        block(f, x, 40, w - 3, 44, K, str(i), 0.3)
        x += w
    block(f, 560, 40, 190, 44, H, "A 區", 0.35); block(f, 760, 40, 190, 44, M, "B 區", 0.35)
    f.text(20, 106, "七筆層紀錄，載入一次", "sm").text(560, 106, "兩塊各放得下最大的張量（512）", "sm")
    f.text(20, 150, "第幾層", "sm").text(20, 190, "輸入", "sm").text(20, 236, "輸出", "sm")
    for k in range(7):
        x = 110 + k * 130
        f.text(x + 50, 150, str(k), "lbl", "middle")
        a, b = (("A", H), ("B", M)) if k % 2 == 0 else (("B", M), ("A", H))
        block(f, x, 168, 100, 32, a[1], a[0], 0.35)
        block(f, x, 214, 100, 32, b[1], b[0], 0.35)
        if k < 6:
            f.arrow((x + 102, 226), (x + 128, 192))
    f.text(20, 282, "箭頭是同一塊記憶體，只是換個說法：上一層的輸出位置，就是下一層的輸入位置。一個位元組都沒有搬。", "key")
    f.text(20, 310, "層紀錄要對齊 4 個位元組，在檔案裡是一筆接一筆，所以載入時逐筆放到對齊的位置。", "sm")
    return f


def three_builds():
    f = Fig(360, "同一份 src/npu 編成三種：x86 的模擬器、QEMU 載入的函式庫、riscv64 的 Linux 程式；標準答案由 NumPy 另外算，四邊的檢查碼都相同")
    f.box(20, 120, 200, 70, ("lbl", "src/npu/*.cpp"), ("sm", "功能模型、NPU 模型"), kind="model", center=True)
    for i, (a, b, c) in enumerate((
            ("x86 的模擬器", "RV32 韌體 npu_demo", "第 18 章"),
            ("x86 的函式庫", "QEMU 裡的 NPU", "第 45 章"),
            ("riscv64 的程式", "bxnpu_run --check", "這一章"))):
        y = 40 + i * 80
        f.arrow((222, 155), (318, y + 30))
        f.box(320, y, 260, 60, ("lbl", a), ("sm", f"{b}（{c}）"), kind="guest" if i < 2 else "host", center=True)
        f.arrow((582, y + 30), (698, 155))
    f.box(320, 284, 260, 56, ("lbl", "NumPy"), ("sm", "scripts/golden/，另外寫的一份"), stroke="key", center=True)
    f.arrow((582, 312), (698, 176))
    f.box(700, 110, 320, 90, ("lbl", "每一層的檢查碼都相同"), ("sm", "2100 層、每一個位元組"), ("sm", "287 / 300，735900 週期"), stroke="ok", center=True)
    f.text(700, 250, "前三個是同一份程式：它們相同，", "sm").text(700, 272, "只能說「沒有編壞、沒有接錯」。", "sm")
    f.text(700, 302, "和 NumPy 相同，才能說「算對了」。", "key")
    return f


def raii():
    f = Fig(300, "NpuSession 的建構子依序開檔、查資訊、對應；中途失敗時解構子不會執行，已經拿到的要自己還；離開範圍時解構子反過來歸還")
    f.text(20, 28, "正常", "lbl").text(20, 158, "對應失敗", "lbl")
    for x, w, t, c in ((110, 110, "open", H), (224, 110, "INFO", H), (338, 110, "mmap", H), (452, 260, "做 2100 層", M), (716, 130, "munmap", H), (850, 130, "close", H)):
        block(f, x, 44, w, 38, c, t, 0.35)
    f.text(280, 104, "建構子", "sm", "middle").text(848, 104, "解構子：離開範圍就會跑，丟例外離開也一樣", "sm", "middle")
    for x, w, t, c in ((110, 110, "open", H), (224, 110, "INFO", H), (338, 110, "mmap ✗", BAD), (452, 130, "close", K)):
        block(f, x, 174, w, 38, c, t, 0.35)
    f.text(600, 198, "→ 例外。物件沒有建好，解構子不會跑", "bad")
    f.text(452, 234, "所以建構子要自己收：catch 裡 close，再丟出去", "key")
    f.text(20, 274, "和 QFile、unique_ptr 是同一招。程式直接被殺掉時，C++ 幫不上忙，換核心來收（第 51 章的 release）。", "sm")
    return f


def cost():
    f = Fig(330, "一次呼叫的時間：最便宜的系統呼叫 1.6 微秒，驅動拒絕的 2.1 微秒，NPU 拒絕的約 50 微秒；NPU 自己平均一層 3.5 微秒，大部分時間花在睡著與叫醒")
    x0, k = 330, 10.5
    rows = (("什麼都不做的系統呼叫", 1.6, MUTED), ("查資訊（複製 32 個位元組出來）", 2.0, H), ("驅動看一眼就拒絕", 2.1, H), ("NPU 第 4 個週期就拒絕", 60.0, M))
    for i, (t, v, c) in enumerate(rows):
        y = 36 + i * 46
        f.text(20, y + 20, t, "sm")
        rect(f, x0, y, v * k, 28, c, 0.45)
        f.text(x0 + v * k + 8 if v < 50 else x0 + v * k - 8, y + 20, f"{v:g} 微秒" if v < 50 else "約 50–60 微秒", "lbl", "start" if v < 50 else "end")
    y = 36 + 4 * 46
    f.text(20, y + 20, "NPU 真正在算的時間（平均一層）", "sm")
    rect(f, x0, y, 3.5 * k, 28, G, 0.6)
    f.text(x0 + 3.5 * k + 8, y + 20, "3.5 微秒（350 週期，100 MHz）", "lbl")
    f.text(20, 276, "差的那 50 微秒：睡著、換別人上來、中斷、叫醒、再換回來。NPU 算得再快也省不掉。", "key")
    f.text(20, 304, "所以真的 NPU 一次收很多層，全部做完才中斷一次。這是在 QEMU 上量的，只能比大小，不代表真的晶片。", "sm")
    return f


def check():
    f = Fig(260, "檢查碼只能說這一層不同；--check 每一層都用功能模型算一次，停在第一個不同的地方，指出第幾張、第幾層、哪個座標")
    f.text(20, 28, "只有檢查碼", "lbl").text(20, 142, "加上 --check", "lbl")
    for i in range(7):
        bad = i >= 2
        block(f, 150 + i * 122, 44, 114, 36, BAD if bad else OK, f"第 {i} 層", 0.35)
        c = BAD if i == 2 else OK if i < 2 else MUTED
        block(f, 150 + i * 122, 158, 114, 36, c, f"第 {i} 層" if i <= 2 else "不用看", 0.35 if i <= 2 else 0.08, "lbl" if i <= 2 else "sm")
    f.text(150, 102, "300 張全部算完才印；第 2 層錯，後面跟著全部都錯", "sm")
    f.text(150, 218, "第 0 張、第 2 層（depthwise_conv2d）的 [0, 0, 1]：NPU 是 -37，功能模型是 -36", "bad")
    f.text(20, 248, "故意把第 2 層的 zero point 加 1，跑出來的就是這樣。停在第一個不同的地方，才知道從哪裡查起。", "key")
    return f
