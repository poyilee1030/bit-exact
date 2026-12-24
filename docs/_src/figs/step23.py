"""第 23 章的圖（矩陣乘法引擎）。時間軸照規格 4.2 的順序算出來。"""
from svgkit import Fig


def engine():
    f = Fig(330, "矩陣乘法引擎的方塊圖。上面是控制 gemm_ctrl，它告訴每一塊現在該做什麼。下面是資料走的路：權重和輸入進 MAC 陣列，"
                 "部分和進累加器，累加值進 8 個再量化單元，變成 int8 輸出。資料放在哪裡由外面決定：控制把目前的位置送出去，外面在同一個週期把值放上來")
    f.box(250, 20, 580, 64, ("lbl", "gemm_ctrl：狀態機"), ("sm", "載入、流過、排空、再量化；第幾塊 K、第幾塊 M"), kind="npu", center=True)
    xs = [250, 460, 670]
    for x, t, d in zip(xs, ("mac_array", "acc_bank", "requant × N"), ("第 22 章", "累加器，bias 當初值", "第 21 章，N 份")):
        f.box(x, 180, 160, 70, ("lbl", t), ("sm", d), kind="npu", center=True)
        f.arrow((x + 80, 84), (x + 80, 178), dash=True)
    f.box(20, 180, 180, 70, ("lbl", "外面放資料"), ("sm", "權重、輸入、bias、m、s"), kind="model", center=True)
    f.arrow((200, 215), (248, 215)).arrow((410, 215), (458, 215)).arrow((620, 215), (668, 215)).arrow((830, 215), (888, 215))
    f.box(890, 180, 130, 70, ("lbl", "int8 輸出"), ("sm", "一次 N 個"), center=True)
    f.arrow((250, 52), (110, 52), (110, 178)).text(20, 40, "我要第幾列、第幾個向量", "mono")
    f.text(20, 290, "實線是資料，虛線是控制。這一章只新寫了控制和累加器，另外兩塊是前兩章的。", "sm")
    f.text(20, 314, "左邊那個迴圈是「同一個週期」的事：先說要哪一筆，外面放上來，陣列就用了。Step 24 把外面換成真的緩衝區。", "sm")
    return f


def states():
    f = Fig(330, "控制的狀態機。閒著時看到 start 就進載入，停 N 個週期；接著流過，停 P 個週期；接著排空，停 2N 減 2 個週期。"
                 "排空完，還有下一塊 K 就回到載入，沒有就進再量化，停 P 個週期。再量化完，還有下一塊 M 就回到載入，沒有就回到閒著")
    xs = {"IDLE": 20, "LOAD": 230, "STREAM": 440, "DRAIN": 650, "REQUANT": 860}
    d = {"IDLE": "閒著", "LOAD": "載入：N", "STREAM": "流過：P", "DRAIN": "排空：2N − 2", "REQUANT": "再量化：P"}
    for k, x in xs.items():
        f.box(x, 130, 160, 70, ("lbl", k), ("key" if k != "IDLE" else "sm", d[k]), kind="npu" if k != "IDLE" else "", center=True)
    f.arrow((180, 165), (228, 165)).text(204, 156, "start", "mono", "middle")
    f.arrow((390, 165), (438, 165)).arrow((600, 165), (648, 165)).arrow((810, 165), (858, 165))
    f.text(834, 156, "K 做完", "sm", "middle")
    f.arrow((730, 130), (730, 92), (330, 92), (330, 128)).text(530, 84, "還有下一塊 K：k_base 加 N", "sm", "middle")
    f.arrow((940, 130), (940, 50), (290, 50), (290, 128)).text(610, 42, "還有下一塊 M：m_base 加 N，k_base 歸零", "sm", "middle")
    f.arrow((940, 200), (940, 250), (100, 250), (100, 202)).text(520, 242, "全部做完", "sm", "middle")
    f.text(20, 292, "黃字是停幾個週期。最後一個週期如果又看到 start，直接進下一次的 LOAD，中間不空週期。", "sm")
    f.text(20, 316, "加起來就是規格的 G(P, K, M) ＝ T_m × (T_k × (3N ＋ P − 2) ＋ P)。沒有任何地方算這個公式：它是走出來的。", "sm")
    return f


def example_b():
    n, p, tk, tm = 2, 2, 2, 2
    f = Fig(300, "例子 B 的 28 個週期。N 等於 2、P 等於 2，K 有兩塊、M 有兩塊。每一塊 6 個週期：載入 2、流過 2、排空 2。每兩塊 K 之後再量化 2 個週期。總共 28")
    color = {"L": "var(--c-tool)", "S": "var(--c-npu)", "D": "var(--c-model)", "R": "var(--ok)"}
    w, x0, t = 34, 40, 0
    for m in range(tm):
        for k in range(tk):
            f.text(x0 + t * w + 3 * w, 40, f"M 塊 {m}、K 塊 {k}", "sm", "middle")
            f.line((x0 + t * w + 3, 50), (x0 + (t + 6) * w - 3, 50))
            for ph, cnt in (("L", n), ("S", p), ("D", 2 * n - 2)):
                for i in range(cnt):
                    f.raw(f'<rect x="{x0 + t * w + 1}" y="60" width="{w - 2}" height="50" rx="4" fill="{color[ph]}" opacity="0.45"/>')
                    f.text(x0 + t * w + w / 2, 90, str(t), "mono", "middle")
                    t += 1
        for i in range(p):
            f.raw(f'<rect x="{x0 + t * w + 1}" y="60" width="{w - 2}" height="50" rx="4" fill="{color["R"]}" opacity="0.45"/>')
            f.text(x0 + t * w + w / 2, 90, str(t), "mono", "middle")
            t += 1
    assert t == tm * (tk * (3 * n + p - 2) + p) == 28
    for i, (c, s) in enumerate((("L", "載入 N = 2"), ("S", "流過 P = 2"), ("D", "排空 2N − 2 = 2"), ("R", "再量化 P = 2"))):
        f.raw(f'<rect x="{40 + i * 210}" y="136" width="18" height="18" rx="3" fill="{color[c]}" opacity="0.6"/>')
        f.text(66 + i * 210, 150, s, "sm")
    f.box(20, 180, 490, 96, ("lbl", "K = 3：第二塊只有 1 列有效"), ("sm", "另一列的權重與輸入由引擎換成 0。"), ("sm", "照樣花 6 個週期。"), kind="npu")
    f.box(530, 180, 490, 96, ("lbl", "M = 3：第二塊只有 1 行有效"), ("sm", "另一行照樣算，但再量化時 out_valid[1] = 0，"), ("sm", "沒有人把它寫出去。"), kind="npu")
    return f


def counter():
    f = Fig(250, "計數器從 0 數到長度減 1。流過 P 等於 3 個週期時，cnt 是 0、1、2，cnt 等於 P 減 1 的那個週期是最後一個，下一個上升緣換狀態，計數器歸零。"
                 "如果寫成 cnt 等於 P，就會多停一個週期")
    f.text(20, 26, "P = 3 的 STREAM", "lbl")
    f.grid(20, 40, [["LOAD", "STREAM", "STREAM", "STREAM", "DRAIN", "DRAIN"], ["7", "0", "1", "2", "0", "1"], ["1", "0", "0", "1", "0", "0"]],
           cw=110, ch=36, names=["state", "cnt", "last"], name_w=80, hot={(0, 1), (0, 2), (0, 3), (1, 1), (1, 2), (1, 3)}, ok={(2, 0), (2, 3)})
    f.text(20, 190, "對：last = (cnt == P − 1)　→ 停 3 個週期（0、1、2）", "ok")
    f.text(20, 214, "錯：last = (cnt == P)　　 → 停 4 個週期（0、1、2、3），後面全部晚一個", "bad")
    f.text(20, 238, "last 是「這個週期是不是最後一個」，換狀態發生在這個週期結束的上升緣。", "sm")
    return f


def columns():
    n, p = 4, 5
    f = Fig(300, "累加器為什麼一行一塊記憶體。陣列的出口是斜的，同一個週期裡，第 0 行寫第 3 列時，第 1 行在寫第 2 列，第 2 行寫第 1 列，第 3 行寫第 0 列。四行的位址都不同")
    f.text(20, 26, "每一格：第 c 行在那個週期寫累加器的第幾列（N = 4、P = 5；週期從第一個結果出來算起）", "lbl")
    rows, hot = [], set()
    for c in range(n):
        rows.append([str(t - c) if 0 <= t - c < p else "" for t in range(p + n - 1)])
        hot.add((c, 3))
    f.grid(20, 44, rows, cw=90, ch=38, cols=[f"+{t}" for t in range(p + n - 1)], names=[f"第 {c} 行" for c in range(n)], name_w=80, hot=hot)
    f.text(20, 260, "黃色那個週期，四行寫的列是 3、2、1、0：一塊大記憶體要 4 個寫入埠，拆成 4 塊就各只要 1 個。", "sm")
    f.text(20, 284, "每一行自己有一個位址計數器：有結果進來就加 1，每一塊開始前歸零。", "sm")
    return f


def overflow():
    f = Fig(270, "溢位只看最後的值。bias 接近 int32 的上限，第一塊加 100 超出了上限，第二塊減 100 又回來，最後在範圍內，所以不算溢位。"
                 "累加器多留一個位元，中途超出也不會壞")
    f.text(20, 26, "bias = 2³¹ − 6；第一塊 K 加 100，第二塊 K 減 100", "lbl")
    f.line((60, 90), (1000, 90), dash=True).text(1000, 82, "int32 的上限 2³¹ − 1", "key", "end")
    pts = [(120, 110, "bias"), (430, 50, "＋100：超出"), (740, 110, "−100：回來")]
    f.arrow((140, 106), (415, 56)).arrow((450, 54), (722, 106))
    for x, y, s in pts:
        f.raw(f'<circle cx="{x if x != 120 else 128}" cy="{y}" r="6" fill="var(--{"bad" if y < 90 else "ok"})"/>')
    f.text(128, 136, "bias", "sm", "middle").text(430, 38, "加完第一塊：超出上限", "bad", "middle").text(740, 136, "加完第二塊：最後的值，在範圍內", "ok", "middle")
    f.box(20, 164, 490, 84, ("lbl", "32 位元的累加器"), ("sm", "超出時繞回最大的負數；減回來之後剛好又對，"), ("sm", "但「有沒有溢位」就分不出來了。"))
    f.box(530, 164, 490, 84, ("lbl", "33 位元（這裡的做法）"), ("sm", "K 最多 8180 時一定放得下，一路加到底；"), ("sm", "再量化時看最高兩個位元一不一樣。"), kind="npu")
    return f
