"""第 45 章的圖（NPU 的外殼與 C 介面）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def split():
    f = Fig(330, "同一份 C++ 的 NPU 模型有三個使用者：自己的模擬器、TLM 平台、QEMU。QEMU 是 C 寫的，中間多一層 C 介面")
    f.box(380, 226, 280, 76, ("lbl", "NpuDevice（C++）"), ("sm", "暫存器、檢查、六種層、週期"), ("sm", "第 11–17 章寫的，這一章沒有改"), kind="model", center=True)
    f.box(20, 30, 250, 64, ("lbl", "bitexact run"), ("sm", "自己的核心與匯流排"), kind="model", center=True)
    f.box(20, 120, 250, 64, ("lbl", "TLM 平台（第 41 章）"), ("sm", "SystemC 的外殼"), kind="model", center=True)
    f.box(770, 30, 250, 64, ("lbl", "QEMU"), ("sm", "核心、匯流排、中斷"), kind="guest", center=True)
    f.box(770, 120, 250, 64, ("lbl", "外殼 bitexact_npu.c"), ("sm", "C，和 QEMU 編在一起"), kind="model", center=True)
    f.arrow((895, 96), (895, 118))
    f.arrow((272, 62), (330, 62), (330, 250), (378, 250)).arrow((272, 152), (310, 152), (310, 270), (378, 270))
    f.text(150, 212, "直接用 C++ 的類別", "sm", "middle")
    f.box(700, 226, 130, 76, ("lbl", "C 介面"), ("sm", "這一章"), stroke="key", center=True)
    f.arrow((895, 186), (895, 264), (832, 264)).arrow((698, 264), (662, 264))
    f.text(20, 324, "模型不寫第二份。要判斷答案對不對，另外有 NumPy 那一份（第 13 章）。", "key")
    return f


def boundary():
    f = Fig(330, "C++ 的名字、類別、例外都過不了 C 的邊界，各有一個在 C 裡的替代品")
    f.text(180, 26, "C++ 這一側", "lbl", "middle").text(520, 26, "為什麼 C 用不了", "lbl", "middle").text(860, 26, "邊界上換成", "lbl", "middle")
    rows = (("_ZN8bitexact3npu9NpuDevice4readEjjRj", "mono", "名字被編譯器改寫過，C 不知道怎麼叫", "extern \"C\"：名字原樣留著"),
            ("NpuDevice 物件", "sm", "C 不知道它多大、裡面有什麼", "bx_npu*：只有指標，不說內容"),
            ("dev.read(…)：成員函式", "sm", "沒有 this 這種東西", "第一個參數就是 npu"),
            ("Bus& dma：虛擬函式", "sm", "沒有繼承", "函式指標＋void *opaque"),
            ("throw std::overflow_error", "mono", "沒有人接，整個 QEMU 被中止", "回傳 BX_NPU_BROKEN，原因用 error() 問"))
    for i, (a, cls, why, b) in enumerate(rows):
        y = 40 + i * 52
        f.box(20, y, 320, 42, (cls, a), kind="model", center=True)
        f.text(520, y + 26, why, "sm", "middle")
        f.box(700, y, 320, 42, ("sm", b), stroke="key", center=True)
        f.raw(f'<path d="M346 {y + 21} H360 M680 {y + 21} H694" stroke="var(--muted)" stroke-width="1.6"/>')
    f.text(20, 322, "最後一個最容易忘：介面上的每一個函式都要先接住例外，再回傳。", "key")
    return f


def table():
    f = Fig(350, "QEMU 執行時才載入函式庫：dlopen 打開檔案，dlsym 找唯一的名字，呼叫它拿到一張函式指標的表；之後都經過這張表呼叫，和 C++ 的虛擬函式表一樣")
    f.box(20, 40, 210, 60, ("lbl", "① dlopen(路徑)"), ("sm", "開機時才打開檔案"), kind="model", center=True)
    f.box(20, 130, 210, 60, ("lbl", "② dlsym"), ("mono", "\"bx_npu_get_api\""), kind="model", center=True)
    f.box(20, 220, 210, 60, ("lbl", "③ 呼叫它"), ("sm", "拿到一張表的位址"), kind="model", center=True)
    f.arrow((125, 102), (125, 128)).arrow((125, 192), (125, 218))
    f.text(340, 32, "bx_npu_api", "lbl")
    for i, (n, note) in enumerate((("version = 1", "先看這一格"), ("create", ""), ("read", ""), ("write", ""), ("irq", ""), ("cycles_to_event", "Step 46 用"), ("run_to_event", "Step 46 用"), ("reset、error…", ""))):
        y = 42 + i * 32
        f.box(340, y, 190, 30, ("mono", n), stroke="key" if i == 0 else None)
        if note:
            f.text(540, y + 20, note, "key" if i == 0 else "sm")
    f.arrow((232, 250), (300, 250), (300, 57), (338, 57))
    f.box(700, 100, 320, 130, ("lbl", "libbitexact_npu.so"), ("sm", "NpuDevice 與它用到的 9 個 .cpp"), ("sm", "其他名字全部藏起來，"), ("sm", "不會和 QEMU 裡的撞名"), kind="model", center=True)
    f.arrow((532, 121), (698, 150)).arrow((532, 153), (698, 166))
    f.text(20, 334, "C++ 的每個有虛擬函式的物件，裡面也藏著一張這樣的表的位址。這裡只是自己動手做一次。", "key")
    return f


def rebuild():
    f = Fig(250, "改了模型只要重編函式庫，QEMU 不用動；改了 C 介面兩邊都要重編，版本號防止新舊混用")
    f.text(20, 58, "改了 NPU 的模型", "lbl").text(20, 78, "（src/npu/*.cpp）", "sm")
    f.box(270, 36, 300, 54, ("lbl", "重編 .so"), ("sm", "幾秒"), stroke="ok", center=True)
    f.box(620, 36, 400, 54, ("lbl", "QEMU 不用動"), ("sm", "下次開機就載入新的"), stroke="ok", center=True)
    f.text(20, 142, "改了 C 介面", "lbl").text(20, 162, "（c_api.h）", "sm")
    f.box(270, 120, 300, 54, ("lbl", "重編 .so"), ("sm", "幾秒"), center=True)
    f.box(620, 120, 400, 54, ("lbl", "QEMU 也要重編"), ("sm", "建置腳本把 c_api.h 算進雜湊，會自己發現"), stroke="bad", center=True)
    f.text(20, 212, "萬一還是混在一起：開機時比 version，不同就說出兩邊各是幾版，不開機。", "key")
    f.text(20, 236, "不檢查的話，表裡多插一格，外殼叫 read 就會叫到別的函式。", "sm")
    return f


def access():
    f = Fig(360, "一次存取的兩種下場：寬度是 4 就進到模型、可能拉起中斷線；寬度不對，QEMU 在門口就擋下，核心進 trap")
    f.box(20, 60, 180, 60, ("lbl", "核心執行 sw"), ("mono", "sw t0, 0x10(a0)"), kind="host", center=True)
    f.arrow((202, 90), (258, 90))
    f.box(260, 60, 190, 60, ("lbl", "寬度是 4、有對齊？"), ("sm", ".valid，QEMU 檢查"), kind="guest", center=True)
    f.arrow((452, 90), (508, 90))
    f.text(480, 80, "是", "ok", "middle")
    f.box(510, 60, 190, 60, ("mono", "npu_write()"), ("sm", "外殼"), kind="model", center=True)
    f.arrow((702, 90), (758, 90))
    f.text(730, 80, "表", "sm", "middle")
    f.box(760, 60, 260, 60, ("mono", "NpuDevice::write"), ("sm", "模型改暫存器、可能啟動"), kind="model", center=True)
    f.arrow((890, 122), (890, 188))
    f.box(760, 190, 260, 56, ("mono", "irq() → 1"), ("sm", "IRQ_EN 而且 DONE 或 ERROR"), kind="model", center=True)
    f.arrow((758, 218), (702, 218))
    f.box(510, 190, 190, 56, ("mono", "qemu_set_irq(1)"), ("sm", "外殼每次寫完都問一次"), kind="model", center=True)
    f.arrow((508, 218), (202, 218))
    f.text(355, 208, "線：接到 mip.MEIP", "ok", "middle")
    f.box(20, 190, 180, 56, ("lbl", "核心"), ("sm", "開了中斷就進 trap"), kind="host", center=True)
    f.arrow((355, 122), (355, 150), (110, 150), (110, 188))
    f.text(366, 146, "不是：讀 mcause = 5，寫 mcause = 7", "bad")
    f.text(20, 296, "中斷線是位準，不是一次性的通知：只要條件還在就一直高著，清掉 DONE 才會放開。", "key")
    f.text(20, 322, "所以外殼不判斷「這次要不要拉」，每次都把模型現在的值照抄到線上，抄同樣的值沒有壞處。", "sm")
    return f


def chain():
    f = Fig(300, "三段比較接起來：NpuDevice 等於 C 介面，C 介面等於 QEMU 裡的外殼，所以 QEMU 裡的外殼等於 NpuDevice；qtest 看不到的存取錯誤，另外用真的指令測")
    xs = (20, 400, 780)
    for x, (a, b, kind) in zip(xs, (("NpuDevice", "C++ 的模型", "model"), ("C 介面", "libbitexact_npu.so", "model"), ("QEMU 裡的外殼", "經過 QEMU 的匯流排", "guest"))):
        f.box(x, 40, 240, 60, ("lbl", a), ("sm", b), kind=kind, center=True)
    for x, a, b, c in ((330, "20 萬次隨機操作", "GoogleTest", "含讀寫 RAM、算完整層"), (710, "2 萬次隨機讀寫", "qtest 與 ctypes", "含重設、中斷線")):
        f.text(x, 66, "＝", "ok", "middle")
        f.raw(f'<path d="M{x} 78 V126" stroke="var(--muted)" stroke-dasharray="4 3"/>')
        f.box(x - 110, 128, 220, 78, ("lbl", a), ("sm", b), ("sm", c), stroke="ok", center=True)
    f.text(20, 246, "qtest 有一個盲點：寬度不對時，它讀到 0、寫了沒事，看不到錯誤。", "bad")
    f.text(20, 272, "所以「核心要收到 access fault」用一支組語程式測，模擬器與 QEMU 都跑同一支。", "key")
    return f
