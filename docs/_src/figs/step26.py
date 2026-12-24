"""第 26 章的圖（RTL 接上模擬器）。第 0 層的時間表照規格 9.1：啟動 4、讀紀錄 44、讀輸入 24、計算 236、寫輸出 80。"""
from svgkit import Fig

SEG = [("啟動", 4), ("讀紀錄", 44), ("讀輸入", 24), ("計算", 236), ("寫輸出", 80)]
assert sum(n for _, n in SEG) == 388


def rect(f, x, y, w, h, color, op=0.5):
    f.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="3" fill="{color}" opacity="{op}"/>')


def swap():
    f = Fig(390, "同一支韌體，NPU 可以換三種做法。韌體在 RV32IM 核心上跑，經匯流排讀寫 NpuDevice 的暫存器。NpuDevice 負責暫存器、啟動時的檢查與中斷，"
                 "裡面算一層的可以是功能模型、架構模型，或 RTL。三種都經同一條匯流排讀寫 RAM，做完拉中斷線")
    f.box(20, 40, 170, 80, ("lbl", "npu_demo_irq.elf"), ("sm", "韌體，一個位元組不改"), kind="guest", center=True)
    f.box(20, 190, 170, 80, ("lbl", "RV32IM 核心"), ("sm", "C++"), kind="model", center=True)
    f.box(300, 190, 190, 80, ("lbl", "NpuDevice"), ("sm", "暫存器、檢查、中斷；C++"), kind="model", center=True)
    f.box(620, 40, 400, 66, ("lbl", "功能模型"), ("sm", "--npu-model=functional：答案對，固定 16 個週期"), kind="model", center=True)
    f.box(620, 130, 400, 66, ("lbl", "架構模型"), ("sm", "--npu-model=cycle：答案和週期都照規格"), kind="model", center=True)
    f.box(620, 220, 400, 76, ("lbl", "npu_core（RTL）"), ("sm", "--npu-model=rtl：Verilator 把 SystemVerilog 編成 C++"), kind="npu", center=True)
    f.arrow((105, 120), (105, 188)).arrow((190, 220), (298, 220)).text(244, 211, "MMIO", "mono", "middle")
    f.arrow((300, 248), (192, 248), dash=True).text(244, 266, "中斷", "sm", "middle")
    f.arrow((490, 230), (555, 230), (555, 73), (618, 73)).arrow((490, 230), (555, 230), (555, 163), (618, 163)).arrow((490, 230), (555, 230), (555, 258), (618, 258))
    f.box(300, 330, 190, 44, ("lbl", "RAM"), kind="model", center=True)
    f.arrow((820, 296), (820, 352), (492, 352)).text(656, 343, "DMA：層紀錄、輸入、輸出", "sm", "middle")
    f.text(20, 352, "三選一，其他都不動。", "key")
    return f


def lockstep():
    f = Fig(330, "核心走一步，NPU 走一個時脈。寫 START 的那條 store 是第 0 步，RTL 走週期 0。之後核心每執行一條指令，RTL 走一個週期。"
                 "第 387 個週期 done 舉起來，DONE 設起、中斷線拉高，下一條指令開始前核心就進中斷")
    f.text(20, 26, "核心走一步，RTL 走一個時脈", "lbl")
    cols = ["sw START", "addi", "lw", "…", "wfi", "（進中斷）"]
    ex = ["週期 0", "週期 1", "週期 2", "…", "週期 387", "閒著"]
    f.grid(20, 44, [cols, ex], cw=140, ch=44, names=["核心", "RTL"], name_w=70, hot={(0, 0), (1, 0)}, ok={(1, 4), (0, 5)})
    f.text(20, 170, "週期 387：done = 1 → 裝置設起 DONE，中斷線拉高 → 下一條指令開始之前，核心進中斷。", "ok")
    f.box(20, 192, 490, 110, ("lbl", "NpuDevice::tick() 在 RTL 模式做的事"), ("mono", "看 RTL 要不要搬 → 要就讀寫 RAM"), ("mono", "eval()、clk 拉高、clk 放下"), ("mono", "看到 done → 更新暫存器"), kind="model")
    f.box(530, 192, 490, 110, ("lbl", "為什麼要一步一步對齊"), ("sm", "輪詢幾次、第幾條指令被打斷，都看 NPU 花了幾個週期。"), ("sm", "RTL 差一個週期，韌體走的步數就不同，"), ("sm", "回歸比的就是這個數字。"), kind="npu")
    return f


def dma_time():
    f = Fig(360, "DMA 什麼時候碰 RAM。架構模型在啟動的那一刻一次讀完層紀錄與輸入，在第 388 個週期一次寫完輸出。RTL 在週期 4 到 47 讀層紀錄，48 到 71 讀輸入，308 到 387 寫輸出。"
                 "韌體如果在啟動之後馬上改輸入，架構模型用舊的，RTL 用新的")
    f.text(20, 26, "第 0 層的 388 個週期（計算那一段畫短了）", "lbl")
    show = {"啟動": 70, "讀紀錄": 170, "讀輸入": 130, "計算": 260, "寫輸出": 230}
    col = {"啟動": "var(--c-tool)", "讀紀錄": "var(--c-model)", "讀輸入": "var(--c-model)", "計算": "var(--c-npu)", "寫輸出": "var(--c-model)"}
    x, t = 150, 0
    f.text(20, 78, "RTL", "lbl")
    for n, k in SEG:
        rect(f, x, 54, show[n] - 3, 40, col[n])
        f.text(x + show[n] / 2, 79, n, "sm", "middle")
        f.text(x, 112, str(t), "mono")
        if n == "讀輸入":
            xin = x
        x += show[n]
        t += k
    f.text(x - 3, 112, "388", "mono", "end")
    f.text(20, 164, "架構模型", "lbl")
    f.line((150, 160), (x - 3, 160))
    f.box(150, 140, 130, 40, ("sm", "一次讀完"), kind="model", center=True)
    f.box(x - 133, 140, 130, 40, ("sm", "一次寫完"), kind="model", center=True)
    f.text(20, 218, "韌體在這裡改輸入：", "bad")
    f.arrow((230, 206), (230, 186)).text(246, 218, "架構模型已經讀完，用舊的；RTL 還沒讀，用新的。答案不同。", "sm")
    f.box(20, 240, 490, 96, ("lbl", "所以規格多了一條約定"), ("sm", "BUSY 的時候，軟體不可以改這一層的層紀錄與輸入，"), ("sm", "也不可以去讀輸出區。守約定，兩種做法就分不出來。"), kind="ref")
    f.box(530, 240, 490, 96, ("lbl", "真的晶片也有這條規則"), ("sm", "驅動程式的說法是「這塊緩衝區在 DMA 手上」。"), ("sm", "違反時多半不會每次都錯，是最難查的一種。"), kind="tool")
    return f


def compare():
    f = Fig(330, "三份實作互相驗證。功能模型和 NumPy 比答案，架構模型和功能模型比答案、和規格公式比週期，RTL 和功能模型比答案、和架構模型比每一層的計算、搬運、等待")
    f.box(20, 40, 200, 70, ("lbl", "NumPy"), ("sm", "照規格另外寫的"), kind="ref", center=True)
    f.box(20, 190, 200, 70, ("lbl", "規格的公式"), ("sm", "週期、位元組"), kind="ref", center=True)
    f.box(410, 40, 200, 70, ("lbl", "功能模型"), ("sm", "C++"), kind="model", center=True)
    f.box(410, 190, 200, 70, ("lbl", "架構模型"), ("sm", "C++"), kind="model", center=True)
    f.box(800, 115, 200, 70, ("lbl", "RTL"), ("sm", "SystemVerilog"), kind="npu", center=True)
    f.arrow((222, 75), (408, 75)).text(315, 66, "答案", "sm", "middle")
    f.arrow((222, 225), (408, 225)).text(315, 216, "週期", "sm", "middle")
    f.arrow((510, 112), (510, 188)).text(520, 154, "答案", "sm")
    f.arrow((612, 75), (700, 75), (700, 138), (798, 138)).text(706, 100, "答案、累加值", "sm")
    f.arrow((612, 225), (700, 225), (700, 162), (798, 162)).text(706, 210, "每一段的週期", "sm")
    f.text(20, 296, "箭頭是「拿來當標準答案」。RTL 錯了，就往左邊找第一個不同的地方。", "sm")
    f.text(20, 318, "晶片公司的驗證也是這個形狀：C-Model 先寫好，RTL 寫出來之後拿它當參考。", "sm")
    return f


def locate():
    f = Fig(300, "突變：把權重當成無號數。權重 −3 存成 8 位元的 253，正確的做法延伸成 −3，錯的延伸成 253。乘上 x 等於 10，得到 −30 或 2530，差 2560。只有負的權重會錯，正的都對")
    f.text(20, 26, "把權重當成無號數：同樣 8 個位元，延伸的方式錯了", "lbl")
    f.grid(20, 40, [["−3", "1111 1101", "…1111 1101", "−3", "−30"], ["−3", "1111 1101", "…0000 1111 1101", "253", "2530"], ["3", "0000 0011", "…0000 0011", "3", "30"]],
           cw=165, ch=40, cols=["權重", "8 個位元", "延伸之後", "變成", "× 10"], names=["對", "錯", "正數"], name_w=60, ok={(0, 3), (0, 4)}, bad={(1, 3), (1, 4)})
    f.text(20, 214, "每遇到一個負的權重，累加值就多 256 × x。正的權重都對，所以不是每個輸出都錯。", "sm")
    f.box(20, 232, 1000, 50, ("sm", "累加值就已經不同 → 錯在乘加，或搬進來的資料；累加值相同、輸出不同 → 錯在再量化。定位工具就靠這一刀先切一半。"), kind="host")
    return f


def speed():
    f = Fig(270, "跑 300 張影像要幾秒，Release 建置。功能模型 0.018 秒，架構模型 0.040 秒，RTL 0.55 秒，大約是架構模型的 14 倍")
    f.text(20, 26, "300 張影像，Release 建置（雲端機器，跑 3 次取中間）", "lbl")
    for i, (n, s, c) in enumerate((("功能模型", 0.018, "var(--c-model)"), ("架構模型", 0.040, "var(--c-model)"), ("RTL", 0.55, "var(--c-npu)"))):
        y = 50 + i * 46
        f.text(20, y + 22, n, "sm")
        rect(f, 130, y, s * 1300, 32, c, 0.6)
        f.text(130 + s * 1300 + 10, y + 22, f"{s} 秒", "mono")
    f.text(20, 214, "RTL 約是架構模型的 14 倍：每個週期都要把 64 個 PE、8 個再量化單元全部算一次。", "sm")
    f.text(20, 238, "這還是很小的 NPU，晶片越大差得越多。所以軟體先在 C-Model 上寫，不等 RTL。", "sm")
    return f
