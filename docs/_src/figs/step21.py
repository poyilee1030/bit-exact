"""第 21 章的圖（再量化單元的 RTL）。數字用規格的定義算出來，不手填。"""
from svgkit import Fig


def srdhm_parts(a, b):
    ab = a * b
    n = ab + (2**30 if ab >= 0 else 1 - 2**30)
    floor = n >> 31
    trunc = -((-n) >> 31) if n < 0 else floor
    return floor, trunc


def rdbpot(x, e):
    mask = (1 << e) - 1
    return (x >> e) + (1 if (x & mask) > (mask >> 1) + (x < 0) else 0)


def pipeline():
    acc, m, s, zp, lo, hi = -1962862, 74802, -2, 123, 44, 118
    high = srdhm_parts(acc, m)[1]
    scaled = rdbpot(high, -s)
    out = max(lo, min(hi, scaled + zp))
    assert (high, scaled, out) == (-68, -17, 106)
    f = Fig(270, f"再量化單元的四段。累加值 {acc} 進來，第一段左移並夾值，這裡位移是負的，所以不變。第二段乘上定點乘數再除以 2 的 31 次方，"
                 f"得到 {high}。第三段除以 2 的 2 次方，得到 {scaled}。第四段加上 zero point {zp}，得到 {out}，夾到活化範圍。每一段的結果都拉成輸出腳")
    f.text(20, 26, "一組真的輸入：acc = −1962862、m = 74802、shift = −2、zp = 123、活化範圍 [44, 118]", "lbl")
    names = [("1 左移、夾值", "62 位元 → 32", "shifted"), ("2 SRDHM", "× m ÷ 2³¹，.5 往 +∞", "high"),
             ("3 RDBPOT", "÷ 2^right，.5 遠離 0", "scaled"), ("4 加 zp、夾值", "33 位元 → 8", "result")]
    vals = [acc, high, scaled, out]
    f.text(20, 106, "acc", "mono")
    x = 70
    f.arrow((48, 102), (68, 102))
    for (t, d, port), v in zip(names, vals):
        f.box(x, 60, 190, 84, ("lbl", t), ("sm", d), kind="npu", center=True)
        f.arrow((x + 95, 144), (x + 95, 178))
        f.box(x + 5, 180, 180, 56, ("mono", port), ("key", f"{v}".replace("-", "−")), center=True)
        if x < 700:
            f.arrow((x + 190, 102), (x + 243, 102))
        x += 245
    f.text(20, 260, "下排四個輸出腳只給測試看：第一個和模型不同的，就是寫錯的那一段。", "sm")
    return f


def truncate():
    f = Fig(300, "向 0 截斷和算術右移的差別。數線上 −2 到 2。正數 1.5，兩種都往左落到 1。負數 −1.5，算術右移往左落到 −2，向 0 截斷往右落到 −1。"
                 "所以負數而且除不盡時，移位的結果要再加 1")
    def px(v):
        return 520 + v * 190
    f.line((90, 120), (950, 120))
    for v in range(-2, 3):
        f.line((px(v), 112), (px(v), 128))
        f.text(px(v), 148, str(v).replace("-", "−"), "mono", "middle")
    f.text(px(1.5), 60, "1.5", "key", "middle").text(px(-1.5), 60, "−1.5", "key", "middle")
    f.line((px(1.5), 68), (px(1.5), 118), dash=True).line((px(-1.5), 68), (px(-1.5), 118), dash=True)
    f.arrow((px(1.5) - 4, 94), (px(1) + 4, 108)).text(px(1.25) - 8, 84, "兩種都到 1", "ok", "end")
    f.arrow((px(-1.5) - 4, 94), (px(-2) + 4, 108)).text(px(-1.75) - 8, 84, "移位：−2", "bad", "end")
    f.arrow((px(-1.5) + 4, 94), (px(-1) - 4, 108)).text(px(-1.25) + 8, 84, "向 0 截斷：−1", "ok")
    f.box(20, 180, 480, 100, ("lbl", ">>>（算術右移）＝ 向下取整"), ("sm", "直接丟掉低位元，結果永遠往左邊（更小）靠。"),
          ("sm", "正數時剛好就是往 0 靠，負數時是往遠處靠。"), kind="npu")
    f.box(540, 180, 480, 100, ("lbl", "規格的 ÷ ＝ C++ 的整數除法"), ("sm", "往 0 靠。硬體的做法：先移位，"),
          ("sm", "負數而且被丟掉的 31 個位元不全是 0 時，再加 1。"), kind="ref")
    return f


def rounding():
    f = Fig(292, "RDBPOT 用遮罩和門檻做四捨五入，以除以 4 為例。x 等於 6 時，餘數是 2，門檻是 1，餘數大於門檻，所以進位：1 加 1 等於 2。"
                 "x 等於 −6 時，餘數也是 2，門檻多 1 變成 2，餘數沒有大於門檻，不進位：結果是 −2。兩邊都遠離 0")
    f.text(20, 26, "÷ 4（right = 2）：被移掉 2 個位元，遮罩 mask = 0…0011", "lbl")
    for i, (x, col) in enumerate(((6, 20), (-6, 540))):
        e = 2
        mask = 3
        rem = x & mask
        thr = (mask >> 1) + (x < 0)
        neg = f"{mask >> 1} + 1（負數）= " if x < 0 else ""
        bits = format(x & 0xFF, "08b")
        sx = str(x).replace("-", "−")
        f.text(col, 62, f"x = {sx}（{sx} ÷ 4 = {str(x / 4).replace('-', '−')}，剛好 .5）", "key")
        f.grid(col, 76, [list(bits)], cw=40, ch=32, hot={(0, 6), (0, 7)})
        f.text(col + 370, 97, "黃色：餘數", "sm")
        f.box(col, 128, 480, 84, ("mono", f"remainder = {rem}，threshold = {neg}{thr}"),
              ("mono", f"remainder > threshold？{'是 → 加 1' if rem > thr else '否 → 不加'}"),
              ("mono", f"(x >>> 2) = {str(x >> e).replace('-', '−')} → 結果 {str(rdbpot(x, e)).replace('-', '−')}"), kind="npu")
    f.text(20, 244, "移位永遠往左靠，所以正數的 .5 要加 1 才會遠離 0（1 → 2），負數的 .5 不能加（−2 已經比 −1.5 遠了）。", "sm")
    f.text(20, 270, "負數的門檻多 1，做的就是這件事：一個加法器，不用另外寫一條負數的路。", "sm")
    return f


def signed():
    v = -68 & 0xFFFFFFFF
    assert v >> 2 == 1073741807
    f = Fig(300, "同一行裡混進一個無號數，整個運算式就變成無號。上面是錯的寫法：high 右移 2 位，加上一個無號的 0 或 1，右移變成補 0，−68 變成 1073741807。"
                 "下面是對的寫法：把後面那一項用 $signed 轉成有號，右移補符號位元，結果是 −17")
    f.text(20, 26, "high = −68，右移 2 位（−68 ÷ 4 = −17）", "lbl")
    f.text(20, 66, "錯", "bad").text(50, 66, "(high >>> right) + 32'(remainder > threshold)", "mono")
    f.text(620, 66, "比較的結果是無號 → 整行都當無號", "bad")
    f.grid(20, 80, [["00", "11 1111", "1111 1111", "1111 1111", "1110 1111"]], cw=90, ch=34, bad={(0, 0)})
    f.text(510, 102, "= 1073741807", "bad").text(660, 102, "左邊補 0", "sm")
    f.line((20, 140), (1020, 140), dash=True)
    f.text(20, 176, "對", "ok").text(50, 176, "(high >>> right) + $signed(32'(remainder > threshold))", "mono")
    f.text(620, 176, "兩項都是有號 → >>> 才是算術右移", "ok")
    f.grid(20, 190, [["11", "11 1111", "1111 1111", "1111 1111", "1110 1111"]], cw=90, ch=34, ok={(0, 0)})
    f.text(510, 212, "= −17", "ok").text(660, 212, "左邊補符號位元", "sm")
    f.text(20, 262, "規則：一個運算式裡只要有一個運算元是無號，全部的運算元都當成無號，連移位也是。", "sm")
    f.text(20, 284, "正數不受影響，所以用正數試一試會以為寫對了。Verilator 的 -Wall 也沒有警告。", "sm")
    return f


def onecycle():
    f = Fig(290, "一個週期做完，和切成管線的差別。上面是這一步的寫法：四段電路接在一起，訊號要在一個週期內走完全部，時脈不能太快。"
                 "下面是真的晶片常見的寫法：中間插三排正反器，每一段各佔一個週期，時脈可以快很多，但每個值晚三個週期才出來")
    f.text(20, 26, "這一步：全部組合邏輯，一個週期走完", "lbl")
    xs = [120, 330, 540, 750]
    names = ["左移夾值", "SRDHM", "RDBPOT", "加 zp 夾值"]
    f.box(20, 44, 60, 60, ("sm", "FF"), center=True)
    f.box(960, 44, 60, 60, ("sm", "FF"), center=True)
    for i, (x, n) in enumerate(zip(xs, names)):
        f.box(x, 44, 170, 60, ("lbl", n), kind="npu", center=True)
        f.arrow((80 if i == 0 else xs[i - 1] + 170, 74), (x - 2, 74))
    f.arrow((920, 74), (958, 74))
    f.text(520, 128, "最慢的一條路 = 四段的延遲加起來，它決定時脈能多快", "key", "middle")
    f.text(20, 170, "真的晶片：切成管線", "lbl")
    xs = [100, 335, 570, 805]
    f.box(20, 188, 50, 60, ("sm", "FF"), center=True)
    for i, (x, n) in enumerate(zip(xs, names)):
        f.box(x, 188, 130, 60, ("lbl", n), kind="npu", center=True)
        f.arrow(((70 if i == 0 else xs[i - 1] + 195), 218), (x - 2, 218))
        f.box(x + 155, 188, 40, 60, ("sm", "FF"), center=True, stroke="key")
        f.arrow((x + 130, 218), (x + 153, 218))
    f.text(520, 274, "最慢的路只剩一段；代價是每個值多等 3 個週期。一個週期仍然可以送進一個新的值", "key", "middle")
    return f
