"""第 39 章的圖（SystemC 起步）。"""
from svgkit import Fig

M, G, H, K = "var(--c-model)", "var(--c-guest)", "var(--c-host)", "var(--key)"


def rect(f, x, y, w, h, color, op=0.4, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:.1f}" y="{y:g}" width="{w:.1f}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def loop():
    f = Fig(330, "SystemC 的排程：先把可以跑的程序都跑完，再把寫過的 signal 一起換上新值；換了值叫醒更多程序就再來一輪，時間不動；沒有人可以跑了，才跳到下一個事件的時間")
    f.box(20, 40, 280, 70, ("lbl", "① 跑"), ("sm", "可以跑的程序，一個一個跑完"), stroke="c-model", center=True)
    f.box(380, 40, 280, 70, ("lbl", "② 換"), ("sm", "寫過的 sc_signal 一起換上新值"), stroke="c-guest", center=True)
    f.box(740, 40, 280, 70, ("lbl", "③ 有人被叫醒？"), ("sm", "值變了，或收到通知"), center=True)
    f.arrow((302, 75), (378, 75)).arrow((662, 75), (738, 75))
    f.raw('<path d="M880 112 V160 H160 V116" stroke="var(--muted)" fill="none" stroke-width="1.6"/>')
    f.raw('<path d="M160 112 l-5 10 h10 z" fill="var(--muted)"/>')
    f.text(520, 152, "有：再來一輪。時間沒有動（一個 delta cycle）", "key", "middle")
    f.box(740, 200, 280, 70, ("lbl", "④ 時間往前跳"), ("sm", "直接跳到最近的事件"), stroke="c-host", center=True)
    f.raw('<path d="M960 112 V196" stroke="var(--muted)" fill="none" stroke-width="1.6"/><path d="M960 200 l-5 -10 h10 z" fill="var(--muted)"/>')
    f.text(972, 185, "沒有", "sm")
    f.raw('<path d="M738 235 H90 V116" stroke="var(--muted)" fill="none" stroke-width="1.6"/><path d="M90 112 l-5 10 h10 z" fill="var(--muted)"/>')
    f.text(20, 312, "① 裡誰先誰後，標準沒有規定。寫得對的模型，順序不影響結果。", "key")
    return f


def order():
    f = Fig(330, "同一個時脈上升緣，兩格正反器要更新。用 sc_signal 時，兩種順序都對；用一般變數時，第一格先跑的話，第二格讀到剛寫進去的新值，資料一個週期衝到底")
    f.text(20, 24, "一串兩格：輸入 5，目前是 3、1。正確的下一個樣子是 5、3", "lbl")
    for col, (title, cls) in enumerate((("第二格先跑", "sm"), ("第一格先跑", "sm"))):
        f.text(400 + col * 340, 56, title, "lbl", "middle")
    f.text(20, 102, "sc_signal", "ok").text(20, 222, "一般變數", "bad")

    def pair(x, y, a, b, good):
        f.box(x, y, 90, 44, ("lbl", a), stroke="ok" if good else "bad", center=True)
        f.box(x + 98, y, 90, 44, ("lbl", b), stroke="ok" if good else "bad", center=True)
    for col in range(2):
        x = 306 + col * 340
        pair(x, 74, "5", "3", True)
        f.text(x + 94, 142, "寫的時候只登記，最後一起換", "sm", "middle")
    pair(306, 194, "5", "3", True)
    f.text(400, 262, "先讀走 3，再蓋掉：剛好對", "sm", "middle")
    pair(646, 194, "5", "5", False)
    f.text(740, 262, "3 已經被蓋掉，讀到 5", "bad", "middle")
    f.text(20, 312, "剛好對的那一種最危險：測試全過，換一版 SystemC、多加一個模組，順序一變就錯。", "key")
    return f


def same():
    f = Fig(250, "同一件事的三種寫法：C++ 自己分兩段、SystemVerilog 用非阻塞指定、SystemC 用 sc_signal")
    f.text(20, 24, "先用舊值算完，再一起換上", "lbl")
    rows = (("C++（第 15 章）", "new_[i] = old_[i-1];", "全部算完之後 swap(old_, new_)", "自己分兩段"),
            ("SystemVerilog（第 20 章）", "stage[i] <= stage[i-1];", "<= 就是「等一下再換」", "語言幫你分"),
            ("SystemC（這一章）", "stage[i]->write(stage[i-1]->read());", "stage 是 sc_signal", "函式庫幫你分"))
    for i, (who, code, how, note) in enumerate(rows):
        y = 40 + i * 58
        f.text(20, y + 28, who, "sm")
        f.box(220, y, 330, 44, ("mono", code), kind="model", center=True)
        f.text(568, y + 28, how, "sm")
        f.text(1020, y + 28, note, "key", "end")
    f.text(20, 236, "三份的輸出逐週期相同（測試裡直接和 RTL 比）。", "ok")
    return f


def two():
    f = Fig(300, "SC_METHOD 每次被叫都從頭跑到尾，不能停；SC_THREAD 可以停在 wait 裡，下次從那裡接著跑")
    f.text(20, 26, "SC_METHOD：每次都從頭跑到尾", "lbl")
    for i in range(6):
        rect(f, 20 + i * 165, 38, 60, 40, M, 0.45)
        f.text(50 + i * 165, 63, "跑完", "lbl", "middle")
    f.text(20, 104, "正反器用它：時脈來一次，做一次。中間不記得做到哪裡，要記的放在成員變數。", "sm")
    f.text(20, 152, "SC_THREAD：停在 wait() 裡，醒來接著跑", "lbl")
    for x, w, s, c, op in ((20, 110, "設定", G, 0.45), (134, 380, "wait(50 ns)", G, 0.08), (518, 110, "通知", G, 0.45), (632, 380, "wait(有人設定)", G, 0.08)):
        rect(f, x, 164, w, 40, c, op, op < 0.1)
        f.text(x + w / 2, 189, s, "lbl", "middle")
    f.text(20, 232, "計時器用它：寫起來就是「等，然後做」。它有自己的堆疊，所以停得住，也比較慢。", "sm")
    f.text(20, 272, "用過 Qt 的話：SC_METHOD 像 slot；SC_THREAD 像一個 QThread 的 run()，但是同一時間只有一個在跑。", "key")
    return f


def jump():
    f = Fig(230, "照週期走的模型每個週期都要叫每個人一次；照事件走的模型直接跳到下一個有事的時間")
    f.text(20, 26, "照週期走（我們的 C++ 模擬器）：每一格都要問一次「到了沒」", "lbl")
    for i in range(50):
        rect(f, 20 + i * 20, 38, 16, 28, M, 0.6 if i in (5, 30) else 0.2)
    f.text(20, 118, "照事件走（SystemC）：只在有事的時候醒來", "lbl")
    f.raw('<path d="M20 146 H1020" stroke="var(--line)" stroke-dasharray="4 3"/>')
    for i in (5, 30):
        rect(f, 20 + i * 20, 132, 16, 28, M, 0.6)
    f.text(20, 194, "事情很少時，照事件走快得多；每個週期都有事時，它反而慢：每次都要排隊、叫醒。", "key")
    return f
