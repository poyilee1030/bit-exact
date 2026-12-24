"""第 22 章的圖（PE 與 MAC 陣列的 RTL）。例子 A 的格子是照規格 4.1 的時序算出來的。"""
from svgkit import Fig

X = [[1, 2], [3, 4], [5, 6]]
W = [[1, -1], [2, 1]]
N = 2


def n(v):
    return str(v).replace("-", "−")


def example_a():
    """{(r, c, t): (p, 部分和)}：第 p 個向量在週期 N + p + r + c 到 PE(r, c)。"""
    out = {}
    for p, x in enumerate(X):
        for c in range(N):
            s = 0
            for r in range(N):
                s += x[r] * W[r][c]
                out[r, c, N + p + r + c] = (p, s)
    return out


def array():
    f = Fig(430, "N 等於 2 的 MAC 陣列。左邊進來一個向量的兩個元素，經過斜切延遲線：第 0 列直接進，第 1 列晚一個週期。四個 PE 排成兩列兩行，"
                 "輸入往右傳，部分和往下傳，每一格之間都隔一個正反器。最下面一列的結果從底部出去。上面有權重匯流排，每個週期載入一列")
    f.text(20, 28, "load_w[c]：載入時，一個週期換一列的權重", "sm")
    for c, x in enumerate((420, 720)):
        f.arrow((x + 95, 36), (x + 95, 58))
        for r, y in enumerate((60, 230)):
            f.box(x, y, 190, 90, ("lbl", f"PE({r}, {c})"), ("mono", f"w = {n(W[r][c])}"), ("sm", "mac = psum_in + w × x"), kind="npu", center=True)
        f.box(x + 70, 176, 50, 28, ("sm", "FF"), center=True, stroke="key")
        f.arrow((x + 95, 150), (x + 95, 174)).arrow((x + 95, 204), (x + 95, 228))
        f.arrow((x + 95, 320), (x + 95, 372))
        f.text(x + 95, 394, f"out_psum[{c}]", "mono", "middle")
    for r, y in enumerate((60, 230)):
        f.text(20, y + 50, f"in_x[{r}]", "mono")
        if r:
            f.box(140, y + 30, 50, 30, ("sm", "FF"), center=True, stroke="key")
            f.arrow((80, y + 45), (138, y + 45)).arrow((190, y + 45), (418, y + 45))
            f.text(210, y + 34, "晚 1 個週期（斜切）", "sm")
        else:
            f.arrow((80, y + 45), (418, y + 45)).text(210, y + 34, "直接進", "sm")
        f.box(640, y + 30, 50, 30, ("sm", "FF"), center=True, stroke="key")
        f.arrow((610, y + 45), (638, y + 45)).arrow((690, y + 45), (718, y + 45))
    f.text(20, 420, "黃框是正反器：資料每經過一個，就晚一個週期。粗看就是第 20 章的延遲線織成一張網。", "sm")
    return f


def timeline():
    ev = example_a()
    f = Fig(290, "規格 4.3 的例子 A，每個週期每個 PE 算出來的部分和。第 0 個向量在週期 2 進 PE(0, 0)，週期 3 同時到 PE(0, 1) 和 PE(1, 0)，"
                 "週期 4 到 PE(1, 1)。最下面一列算出來的就是答案：第 0 行依序是 5、11、17，第 1 行是 1、1、1")
    f.text(20, 26, "每一格：那個 PE 在那個週期算出來的部分和。黃色是第 0 個向量走過的路，綠色是離開陣列的答案", "lbl")
    names, rows, hot, ok = [], [], set(), set()
    for i, (r, c) in enumerate(((0, 0), (0, 1), (1, 0), (1, 1))):
        names.append(f"PE({r}, {c})")
        row = []
        for t in range(7):
            e = ev.get((r, c, t))
            row.append("載入" if t == r else "" if e is None else n(e[1]))
            if e and r == N - 1:
                ok.add((i, t))
            elif e and e[0] == 0:
                hot.add((i, t))
        rows.append(row)
    f.grid(20, 44, rows, cw=100, ch=40, cols=[f"週期 {t}" for t in range(7)], names=names, name_w=90, hot=hot, ok=ok,
           dim={(i, j) for i in range(4) for j in range(2)})
    f.text(20, 270, "第 0 個向量：週期 2 在左上角，週期 3 同時在右上與左下，週期 4 在右下。斜切就是為了讓它們這樣排隊。", "sm")
    return f


def wires():
    f = Fig(330, "PE 之間的線為什麼要多一行一列。x 有 N 列、N 加 1 行：x[r][c] 進 PE，x[r][c+1] 從它出來。"
                 "最左邊的 x[r][0] 接斜切延遲線，最右邊的沒有人接。psum 有 N 加 1 列：最上面的 psum[0][c] 固定是 0")
    for c, x in enumerate((250, 560)):
        f.text(x + 85, 34, f"psum[0][{c}] = 0", "key", "middle").arrow((x + 85, 42), (x + 85, 68))
        for r, y in enumerate((70, 200)):
            f.box(x, y, 170, 60, ("lbl", f"PE({r}, {c})"), kind="npu", center=True)
            f.arrow((x + 85, y + 60), (x + 85, y + 128 if r == 0 else y + 92))
            f.text(x + 95, y + 84, f"psum[{r + 1}][{c}]", "mono")
    for r, y in enumerate((70, 200)):
        f.text(20, y + 35, f"skewed[{r}]", "mono").arrow((100, y + 30), (248, y + 30)).text(150, y + 22, f"x[{r}][0]", "mono")
        f.arrow((420, y + 30), (558, y + 30)).text(455, y + 22, f"x[{r}][1]", "mono")
        f.arrow((730, y + 30), (830, y + 30), dash=True).text(760, y + 22, f"x[{r}][2]", "mono")
        f.text(840, y + 34, "沒有人接", "sm")
    f.text(20, 320, "多一行、多一列之後，每個 PE 的接法都一樣，不必替邊界寫特例。", "sm")
    return f


def width():
    f = Fig(300, "一行 8 個 PE 都是最大的乘積時，部分和一路往負的方向長：每過一列多 −32640，8 列之後是 −261120。"
                 "18 位元有號數最小只到 −131072，從 0 數的第 4 列之後就超過了；19 位元到 −262144，剛好放得下")
    f.text(20, 26, "最壞的情形：w = −128、x' = 255，每一列多 −32640", "lbl")
    x0, scale = 150, 860 / 262144
    for i in range(8):
        v = 32640 * (i + 1)
        y = 48 + i * 25
        bad = v > 131072
        f.text(20, y + 14, f"第 {i} 列之後", "sm")
        f.raw(f'<rect x="{x0}" y="{y}" width="{v * scale:.1f}" height="18" rx="3" fill="var(--{"bad" if bad else "c-npu"})" opacity="0.55"/>')
        f.text(x0 + v * scale - 6, y + 13.5, f"−{v}", "mono", "end")
    for lim, name in ((131072, "18 位元到 −131072"), (262144, "19 位元到 −262144")):
        f.line((x0 + lim * scale, 40), (x0 + lim * scale, 252), dash=True)
        f.text(x0 + lim * scale, 270, name, "key", "middle" if lim < 200000 else "end")
    f.text(20, 292, "19 ＝ 16（一個積）＋ 3（8 個加起來，log₂ 8）。少 1 位元，第 4 列交出來的值就變號了，下一列 PE(5, c) 拿到的是錯的。", "sm")
    return f


def valid():
    f = Fig(230, "資料的正反器裡可能是上一塊留下的舊值，外表看不出真假。旁邊跟著走的一條 1 位元延遲線，說明這個週期出來的值算不算數")
    f.text(20, 26, "第 0 行的出口（N = 2，上一塊剛做完，正在載入下一塊）", "lbl")
    cols = [f"週期 {t}" for t in range(7)]
    f.grid(20, 44, [["舊值", "舊值", "舊值", "5", "11", "17", "舊值"], ["0", "0", "0", "1", "1", "1", "0"]], cw=100, ch=40, cols=cols,
           names=["out_psum[0]", "out_valid[0]"], name_w=110, ok={(0, 3), (0, 4), (0, 5), (1, 3), (1, 4), (1, 5)},
           dim={(0, 0), (0, 1), (0, 2), (0, 6), (1, 0), (1, 1), (1, 2), (1, 6)})
    f.text(20, 186, "真正的電路不會把舊資料「清空」：那要多花週期或多接線。多帶 1 個位元說「這個算數」就夠了。", "sm")
    f.text(20, 210, "架構模型裡對應的是 tag（−1 代表空的）。", "sm")
    return f
