"""第 24 章的圖（緩衝區與位址產生）。例子都是輸入 5×5×1、3×3 same、stride 2，數字照規格第 3 節算出來。"""
from svgkit import Fig

W, STRIDE, PAD = 5, 2, 1
OFF = [fy * W + fx for fy in range(3) for fx in range(3)]                     # 窗口裡的第 k 個
ORG = [(oy * STRIDE - PAD) * W + (ox * STRIDE - PAD) for oy in range(3) for ox in range(3)]  # 第 p 個窗口的左上角
assert OFF == [0, 1, 2, 5, 6, 7, 10, 11, 12] and ORG == [-6, -4, -2, 4, 6, 8, 14, 16, 18]


def datapath():
    f = Fig(400, "資料通路。左邊兩塊緩衝區：IBUF 放輸入，WBUF 放權重與每個通道的參數。位址產生器給 IBUF 八個位址，讀出來的值減掉 zero point，圖外的換成 0，"
                 "送進矩陣乘法引擎。WBUF 直接給引擎權重與參數。引擎的輸出寫進 OBUF。引擎把現在做到哪裡告訴位址產生器")
    f.box(20, 40, 170, 80, ("lbl", "IBUF"), ("sm", "輸入，8 KiB"), kind="npu", center=True)
    f.box(20, 250, 170, 80, ("lbl", "WBUF"), ("sm", "m、s、bias、權重"), kind="npu", center=True)
    f.box(330, 40, 200, 80, ("lbl", "減 zero point"), ("sm", "圖外：換成 0"), kind="npu", center=True)
    f.box(640, 40, 180, 290, ("lbl", "gemm"), ("sm", "第 23 章的引擎"), ("sm", "一次 N 個"), kind="npu", center=True)
    f.box(900, 145, 120, 80, ("lbl", "OBUF"), ("sm", "int8 輸出"), kind="npu", center=True)
    f.box(330, 160, 200, 60, ("lbl", "addr_gen"), ("sm", "這一章的主角"), kind="npu", center=True)
    f.arrow((190, 80), (328, 80)).text(259, 70, "N 個位元組", "sm", "middle")
    f.arrow((530, 80), (638, 80)).text(584, 70, "x − zp", "mono", "middle")
    f.arrow((190, 290), (638, 290)).text(414, 280, "一列權重（N 個）、一個通道的參數（12 個位元組）", "sm", "middle")
    f.arrow((820, 185), (898, 185))
    f.arrow((330, 190), (105, 190), (105, 122), dash=True).text(215, 182, "N 個位址", "sm", "middle")
    f.arrow((430, 160), (430, 122), dash=True).text(440, 146, "是不是圖外", "sm")
    f.arrow((640, 190), (532, 190), dash=True).text(586, 182, "第幾步", "sm", "middle")
    f.text(20, 364, "實線是資料，虛線是控制。第 23 章的「外面放資料」就是左邊這一整塊。", "sm")
    f.text(20, 388, "全部發生在同一個週期：引擎說第幾步 → 算出位址 → 讀記憶體 → 減 zero point → 進陣列。", "sm")
    return f


def window():
    f = Fig(420, "位址等於 org 加 off。左邊是 5 乘 5 的輸入，每一格寫著它在 IBUF 的位址 0 到 24。第 4 個窗口蓋住位址 6、7、8、11、12、13、16、17、18，左上角 org 是 6。"
                 "右邊是窗口裡第 k 個的位移 off：0、1、2、5、6、7、10、11、12。同一列加 1，換列加 3")
    f.text(20, 26, "輸入 5×5×1：每一格的數字是它在 IBUF 的位址", "lbl")
    cells = {(1 + fy, 1 + fx) for fy in range(3) for fx in range(3)}
    f.grid(20, 44, [[str(y * W + x) for x in range(W)] for y in range(W)], cw=60, ch=44, hot=cells - {(1, 1)}, ok={(1, 1)})
    f.text(20, 310, "黃框：第 p = 4 個窗口。", "key").text(20, 334, "綠色：它的左上角 org = 6。", "ok")
    f.text(420, 26, "窗口裡的第 k 個：off", "lbl")
    rows = [[str(k) for k in range(9)], [str(o) for o in OFF], [str(6 + o) for o in OFF]]
    f.grid(420, 44, rows, cw=46, ch=38, names=["k", "off", "org + off"], name_w=90, hot={(2, k) for k in range(9)})
    f.text(420, 206, "off 怎麼走：同一列往右 +1；換列時回到這一列的開頭，再 +5（圖的寬度）。", "sm")
    f.box(420, 232, 600, 76, ("lbl", "照定義：((oy × 2 − 1 + fy) × 5 + (ox × 2 − 1 + fx)) × 1"), ("sm", "每個週期 N 組，每一組好幾個乘法"), kind="ref")
    f.box(420, 322, 600, 76, ("lbl", "這裡：org ＋ off"), ("sm", "兩個都是「上一個加固定的步長」，N 組只要 N 個加法器"), kind="npu")
    return f


def walkers():
    f = Fig(380, "兩個走路的人。載入權重的 8 個週期，k 從 0 走到 7，每個週期把目前的 off 記在一列：第 0 列記 0，第 1 列記 1，第 2 列記 2，第 3 列記 5，依此類推到第 7 列記 11。"
                 "流過的 9 個週期，p 從 0 走到 8，org 是 −6、−4、−2、4、6、8、14、16、18。每個週期八列各自算 org 加自己記住的 off")
    f.text(20, 26, "載入權重（N = 8 個週期）：k 走一步，第 k 列記住自己的 off", "lbl")
    f.grid(20, 44, [[str(o) for o in OFF[:8]]], cw=84, ch=40, cols=[f"第 {k} 列" for k in range(8)], names=["記住的 off"], name_w=100, ok={(0, k) for k in range(8)})
    f.text(20, 146, "流過（P = 9 個週期）：p 走一步，org 換成下一個窗口", "lbl")
    f.grid(20, 164, [[str(o) for o in ORG]], cw=84, ch=40, cols=[f"p = {p}" for p in range(9)], names=["org"], name_w=100, hot={(0, p) for p in range(9)})
    f.text(20, 262, "+2、+2、換列；+2、+2、換列……", "key")
    f.box(20, 284, 490, 72, ("lbl", "k 的那 N 個週期本來就在載入權重"), ("sm", "一個週期一個 k，剛好順便走，不多花時間。"), kind="npu")
    f.box(530, 284, 490, 72, ("lbl", "第二塊 K（k = 8 起）"), ("sm", "k 接著走，off = 12；p 從頭再走一次。"), kind="npu")
    return f


def outside():
    f = Fig(380, "圖外的點不能照位址讀。輸入 5 乘 5，左邊補了一行。座標 (2, −1) 在圖的左邊，照公式算出的位址是 2 乘 5 減 1 等於 9，"
                 "那是 (1, 4)，上一列最右邊的像素，位址完全合法，讀到的卻是別人的資料。所以要用座標判斷，不能用位址判斷")
    f.text(20, 26, "輸入圖（位址 0–24）與左邊補的一行", "lbl")
    rows = [["−1"] + [str(y * W + x) for x in range(W)] for y in range(W)]
    for y in range(W):
        rows[y][0] = str(y * W - 1).replace("-", "−")
    f.grid(20, 60, rows, cw=60, ch=44, cols=["ix = −1", "0", "1", "2", "3", "4"], names=[f"iy = {y}" for y in range(W)], name_w=70,
           bad={(2, 0)}, hot={(1, 5)}, dim={(y, 0) for y in (0, 1, 3, 4)})
    f.text(20, 354, "左邊那一行的數字，是照公式硬算出來的位址。", "sm")
    f.box(500, 60, 520, 88, ("lbl", "(iy, ix) = (2, −1) → 位址 9"), ("sm", "9 是合法的位址，但那是 (1, 4)：上一列最右邊的像素。"), ("bad", "不會當掉，只會安靜地算錯。"), kind="ref")
    f.box(500, 164, 520, 88, ("lbl", "所以用座標判斷"), ("sm", "iy、ix 各有一個計數器，和位址一起走。"), ("sm", "0 ≤ iy < H 而且 0 ≤ ix < W 才是圖內。"), kind="npu")
    f.box(500, 268, 520, 66, ("lbl", "圖外送 0，不是送 zero point"), ("sm", "zero point 減掉 zero point 就是 0，這裡已經減過了。"), kind="npu")
    return f


def weights():
    f = Fig(400, "權重在 WBUF 裡的排列。前面是每個輸出通道 12 個位元組的參數。conv2d 的權重是一個輸出通道接一個輸出通道，每個通道 K 個；陣列一次要同一個 k 的 N 個通道，"
                 "所以 N 個位址每個隔 K。depthwise 的權重是同一個位置的所有通道相鄰，N 個位址每個隔 1，下一個 k 才隔 C_out")
    f.text(20, 26, "conv2d、全連接：OHWI，C_out = 3、K = 4", "lbl")
    f.grid(20, 44, [["參數 0–2"] + [f"{'ABC'[c]}{k}" for c in range(3) for k in range(4)]], cw=70, ch=40, hot={(0, 1 + 4 * c + 1) for c in range(3)})
    f.text(20, 112, "A、B、C 是輸出通道，數字是 k。陣列載入第 k = 1 列時要 A1、B1、C1：每個隔 K = 4。", "sm")
    f.text(20, 170, "depthwise：[FH][FW][C_out]，同樣的 3 個輸出通道、K = 4", "lbl")
    f.grid(20, 188, [["參數 0–2"] + [f"{'ABC'[c]}{k}" for k in range(4) for c in range(3)]], cw=70, ch=40, hot={(0, 1 + 3)})
    f.text(20, 256, "每個輸入通道自己做一次矩陣乘法（這裡 M = 1，一次只要一個）：k 加 1 隔 C_out = 3，通道加 1 隔 1。", "sm")
    f.box(20, 288, 490, 88, ("lbl", "兩個步長就包住兩種排列"), ("mono", "conv2d：dk = 1，dm = K"), ("mono", "depthwise：dk = C_out，dm = 1"), kind="npu")
    f.box(530, 288, 490, 88, ("lbl", "WBUF 前面的參數"), ("sm", "每個輸出通道 m、s、bias 各 4 個位元組。"), ("sm", "載入第一塊時一個週期讀一個通道，存進暫存器。"), kind="npu")
    return f


def ports():
    f = Fig(360, "一個週期要從記憶體讀幾個不相鄰的位元組。IBUF 要 8 個，WBUF 要 8 個權重加 12 個參數，OBUF 寫 8 個相鄰的。真的記憶體一次只有一兩個埠，"
                 "常見做法是拆成很多小塊，或者用行緩衝把最近幾列留在正反器附近")
    f.text(20, 26, "同一個週期，N = 8 列各要一個位元組（p = 4 時）", "lbl")
    want = {6 + o for o in OFF[:8]}
    f.grid(20, 44, [[str(i) for i in range(25)]], cw=36, ch=34, gap=4, hot={(0, i) for i in want})
    f.text(20, 104, "黃色 8 格不相鄰，所以 IBUF 要 8 個讀取埠：每一個埠是一組自己的位址線與選擇器。", "sm")
    rows = [["IBUF", "8 個，不相鄰", "8 個相鄰（從外部記憶體搬進來）"],
            ["WBUF", "8 個權重 ＋ 12 個相鄰的參數", "8 個相鄰"],
            ["OBUF", "8 個相鄰（搬出去）", "8 個相鄰（一次 N 個通道）"]]
    f.grid(20, 126, rows, cw=310, ch=32, cols=["緩衝區", "一個週期讀幾個位元組", "一個週期寫幾個位元組"])
    f.box(20, 270, 490, 76, ("lbl", "這個玩具架構"), ("sm", "直接定成這麼多埠，寫進規格 1.3。模擬時不花錢。"), kind="npu")
    f.box(530, 270, 490, 76, ("lbl", "真的晶片"), ("sm", "SRAM 只有 1、2 個埠：拆成很多小塊（banking），"), ("sm", "或把最近幾列留在行緩衝，一次只讀新的一行。"), kind="ref")
    return f
