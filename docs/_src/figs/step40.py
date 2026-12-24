"""第 40 章的圖（TLM 匯流排）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def wrap():
    f = Fig(350, "原本：Hart 直接呼叫匯流排的 read，匯流排呼叫裝置。TLM：Hart 還是呼叫 read，但是後面換成 BusPort，它把呼叫變成封包，經過 BusTlm 與 DeviceTlm，最後呼叫的還是同一個裝置")
    f.text(20, 26, "原本", "lbl")
    f.box(20, 40, 150, 54, ("lbl", "Hart"), center=True)
    f.box(410, 40, 200, 54, ("lbl", "SystemBus"), ("sm", "查位址表"), center=True)
    f.box(870, 40, 150, 54, ("lbl", "Ram"), center=True)
    f.arrow((172, 67), (408, 67)).text(290, 58, "read(位址)", "mono", "middle")
    f.arrow((612, 67), (868, 67)).text(740, 58, "read(位移)", "mono", "middle")
    f.text(20, 140, "TLM", "lbl")
    f.box(20, 154, 150, 54, ("lbl", "Hart"), center=True)
    f.box(230, 154, 130, 54, ("lbl", "BusPort"), stroke="c-model", center=True)
    f.box(440, 154, 140, 54, ("lbl", "BusTlm"), ("sm", "查位址表"), stroke="c-model", center=True)
    f.box(660, 154, 140, 54, ("lbl", "DeviceTlm"), stroke="c-model", center=True)
    f.box(870, 154, 150, 54, ("lbl", "Ram"), center=True)
    f.arrow((172, 181), (228, 181)).text(200, 172, "read", "mono", "middle")
    f.arrow((362, 181), (438, 181)).text(400, 172, "封包", "key", "middle")
    f.arrow((582, 181), (658, 181)).text(620, 172, "封包", "key", "middle")
    f.arrow((802, 181), (868, 181)).text(835, 172, "read", "mono", "middle")
    f.text(20, 254, "黃色是新寫的；頭尾兩個完全沒有改，所以結果一定拿得來比。", "lbl")
    f.text(20, 284, "中間那一段是業界的標準介面：別家公司的 DMA、CPU 模型，只要也講 TLM-2.0，接上 BusTlm 就能用。", "sm")
    f.text(20, 320, "這種「包一層、換介面」的寫法叫 adapter。好處是舊的東西還在，隨時可以對答案。", "key")
    return f


def payload():
    f = Fig(330, "封包的欄位：命令、位址、資料指標、長度由發起的人填，回應狀態由裝置填。匯流排只能暫時改位址，回來之前要換回去")
    for x, s in ((330, "發起的人（核心）"), (580, "匯流排"), (820, "裝置")):
        f.text(x, 24, s, "lbl", "middle")
    rows = (("命令", "讀或寫", "填", "看", "看"), ("位址", "0x8000_1004", "填", "暫時換成位移", "看到 0x1004"), ("資料指標、長度", "4 個位元組", "填；記憶體是它的", "不碰", "寫入或讀出內容"),
            ("回應狀態", "OK？", "先填「還沒處理」", "找不到裝置時填", "做完時填"), ("花了多久", "delay（不在封包裡）", "從 0 開始", "加上自己的", "加上自己的"))
    hot = {(1, 1), (3, 2), (3, 0), (4, 1), (4, 2)}
    for i, (name, eg, *cells) in enumerate(rows):
        y = 40 + i * 48
        f.text(20, y + 16, name, "lbl").text(20, y + 34, eg, "sm")
        for j, c in enumerate(cells):
            f.box(215 + j * 245, y, 235, 38, ("sm", c), stroke="key" if (i, j) in hot else None, center=True)
    f.text(20, 316, "封包是發起的人的，會重複使用。誰偷偷留著它、或改了不該改的欄位，下一筆交易就會出怪事。", "key")
    return f


def trip():
    f = Fig(300, "一筆讀取的來回：核心發出位址 0x80001004、延遲 0；匯流排加 3 奈秒、換成位移；RAM 加 5 奈秒、填資料與 OK；回到核心時延遲是 8 奈秒")
    xs = (110, 420, 730)
    for x, n in zip(xs, ("BusPort", "BusTlm", "DeviceTlm（RAM）")):
        f.box(x - 100, 20, 200, 40, ("lbl", n), stroke="c-model", center=True)
        f.raw(f'<path d="M{x} 62 V240" stroke="var(--line)" stroke-dasharray="4 3"/>')
    f.arrow((xs[0], 100), (xs[1], 100)).text(265, 92, "0x8000_1004、已花 0 ns", "sm", "middle")
    f.arrow((xs[1], 136), (xs[2], 136)).text(575, 128, "0x1004、已花 3 ns", "sm", "middle")
    f.arrow((xs[2], 176), (xs[1], 176)).text(575, 168, "OK、資料、已花 8 ns", "ok", "middle")
    f.arrow((xs[1], 212), (xs[0], 212)).text(265, 204, "位址換回 0x8000_1004", "sm", "middle")
    f.text(744, 162, "+5 ns", "key").text(440, 122, "+3 ns", "key")
    f.text(20, 270, "b_transport 就是一個函式呼叫：回來的時候整筆做完了。時間只是帶著走的一個數字，誰都還沒有真的等。", "key")
    return f


def errors():
    f = Fig(270, "四種出錯的情況，封包的回應狀態不同；到了 Hart 都是存取錯誤的例外")
    rows = (("位址沒有裝置", "匯流排", "ADDRESS_ERROR"), ("跨過兩個裝置的邊界", "匯流排", "ADDRESS_ERROR"), ("裝置不接受（寫唯讀的暫存器）", "裝置", "GENERIC_ERROR"), ("一次 8 個位元組，裝置只收 1、2、4", "裝置", "BURST_ERROR"))
    f.text(150, 22, "情況", "sm", "middle").text(420, 22, "誰發現的", "sm", "middle").text(620, 22, "回應狀態", "sm", "middle")
    for i, (a, b, c) in enumerate(rows):
        y = 34 + i * 46
        f.box(20, y, 320, 36, ("sm", a), center=True).box(370, y, 100, 36, ("sm", b), center=True).box(520, y, 200, 36, ("mono", c), stroke="bad", center=True)
        f.arrow((342, y + 18), (368, y + 18)).arrow((472, y + 18), (518, y + 18)).arrow((722, y + 18), (816, 120))
    f.box(820, 94, 200, 54, ("lbl", "AccessFault"), ("sm", "Hart 變成例外"), center=True)
    f.text(20, 254, "用回應狀態，不丟 C++ 的例外：封包可能經過好幾家的模型，不能假設大家都會接。", "key")
    return f


def cost():
    f = Fig(250, "跑一條指令的時間：原本 16 奈秒；改成封包之後 31 奈秒；每條指令都讓出一次 CPU 之後 117 奈秒")
    k = 6.4
    rows = (("原本的模擬器", ((16, "16", M),), "63 MIPS"), ("＋ 封包", ((16, "16", M), (15, "15", G)), "32 MIPS"), ("＋ 每條都 wait()", ((16, "16", M), (15, "15", G), (86, "86", H)), "8.5 MIPS"))
    for i, (name, parts, mips) in enumerate(rows):
        y = 24 + i * 54
        f.text(20, y + 24, name, "lbl")
        x = 180
        for w, s, c in parts:
            rect(f, x, y, w * k - 3, 36, c, 0.5)
            f.text(x + w * k / 2, y + 24, s, "lbl", "middle")
            x += w * k
        f.text(x + 10, y + 24, mips, "sm")
    f.text(20, 210, "單位是奈秒（這台電腦的時間，不是模擬的時間）。最貴的不是封包，是每走一步就換一次人。", "key")
    f.text(20, 236, "一次多走幾步再換，就省下來了：下一章的 quantum。", "sm")
    return f
