"""第 34 章的圖（分支預測）。"""
from pathlib import Path

from svgkit import Fig


def rect(f, x, y, w, h, color, op=0.45, dash=False):
    d = ' stroke-dasharray="4 3"' if dash else ""
    f.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="4" fill="{color}" fill-opacity="{op}" stroke="{color}"{d}/>')


def two_questions():
    f = Fig(250, "預測要回答兩個問題：跳不跳，跳去哪。BHT 只答第一個，目標要到 ID 才算得出來，所以猜對還是晚一個週期。BTB 兩個都答，IF 就能接著抓")
    f.box(20, 30, 300, 70, ("lbl", "跳不跳？"), ("sm", "BHT：每條分支記最近的習慣"), kind="model", center=True)
    f.box(20, 140, 300, 70, ("lbl", "跳去哪？"), ("sm", "BTB：記上次去的位址"), kind="model", center=True)
    f.grid(400, 40, [["2", "2", "2"], ["1", "2", "2"], ["0", "2", "2"]], cw=130, ch=34, cols=["猜對，跳了", "猜錯", "分支第一次跳"], names=["不預測", "只有 BHT", "BHT + BTB"], name_w=130,
           ok={(2, 0)}, hot={(1, 0)})
    f.text(400, 204, "表裡是丟掉幾個週期。沒有跳而且猜不跳，都是 0。", "sm")
    f.text(400, 232, "只猜方向，等於知道要轉彎，卻不知道路口在哪。", "key")
    return f


def counter():
    f = Fig(300, "2 位元計數器的四個狀態：0、1 猜不跳，2、3 猜跳。跳了加一，沒跳減一，到底就不動。要連錯兩次才會改變主意")
    for i, (n, t) in enumerate((("0", "很確定不跳"), ("1", "大概不跳"), ("2", "大概跳"), ("3", "很確定跳"))):
        f.box(40 + i * 250, 80, 170, 74, ("lbl", n), ("sm", t), center=True, stroke="bad" if i < 2 else "ok")
        if i < 3:
            f.arrow((210 + i * 250, 100), (288 + i * 250, 100)).arrow((290 + i * 250, 136), (212 + i * 250, 136))
            f.text(250 + i * 250, 92, "跳", "ok", "middle").text(250 + i * 250, 156, "沒跳", "bad", "middle")
    f.text(125 + 250, 66, "開機從這裡開始", "sm", "middle")
    f.text(40, 200, "猜不跳", "bad").text(540, 200, "猜跳", "ok")
    f.text(20, 244, "迴圈結束時沒跳：3 → 2，還是猜跳。下一次進同一個迴圈，第一圈就猜對。", "key")
    f.text(20, 274, "只用 1 位元的話，結束那次就改成「不跳」，下一次進來第一圈又錯。", "sm")
    return f


def ten_rounds():
    f = Fig(300, "十圈的迴圈跑兩遍，分支跳九次、第十次不跳。不預測錯 18 次，1 位元錯 4 次，2 位元錯 3 次")
    f.text(20, 26, "十圈的迴圈跑兩遍。每一格是一次分支，紅色是猜錯", "lbl")
    real = ([1] * 9 + [0]) * 2

    def run(bits):
        out, c = [], 1 if bits == 2 else 0
        for t in real:
            g = c >= 2 if bits == 2 else c == 1
            if bits == 0:
                g = False
            out.append(g != bool(t))
            c = (min(c + 1, 3) if t else max(c - 1, 0)) if bits == 2 else t
        return out
    f.text(20, 64, "真的", "sm")
    for i, t in enumerate(real):
        x = 150 + i * 38 + (14 if i >= 10 else 0)
        f.text(x + 16, 64, "跳" if t else "不", "ok" if t else "sm", "middle")
    for k, (name, bits) in enumerate((("不預測", 0), ("1 位元", 1), ("2 位元", 2))):
        y, miss = 80 + k * 48, run(bits)
        f.text(20, y + 22, name, "lbl")
        for i, m in enumerate(miss):
            x = 150 + i * 38 + (14 if i >= 10 else 0)
            rect(f, x, y, 32, 32, "var(--bad)" if m else "var(--ok)", 0.55 if m else 0.2)
        f.text(950, y + 22, f"錯 {sum(miss)} 次", "bad" if bits < 2 else "ok")
    f.text(20, 250, "2 位元第一遍開頭還沒學會（1 → 2），之後只有「離開迴圈」那一次躲不掉。", "key")
    f.text(20, 278, "這正是單元測試 TenRoundLoopTwice 裡手算的數字：18 與 3。", "sm")
    return f


def btb():
    f = Fig(270, "BTB：用 PC 的低位元選一格，格子裡記著完整的 PC 和目標。PC 相同才算查到。兩條分支可能搶同一格，後來的蓋掉先來的")
    f.box(20, 60, 220, 70, ("lbl", "IF 的 PC"), ("mono", "80000004"), kind="guest", center=True)
    f.arrow((240, 89), (302, 89)).text(284, 58, "[7:2] = 1", "mono", "middle")
    for i, (a, b) in enumerate((("—", "—"), ("80000004", "80000000"), ("80000108", "80000200"), ("—", "—"))):
        y = 40 + i * 34
        f.text(318, y + 21, str(i), "mono", "end")
        for k, v in enumerate((a, b)):
            f.raw(f'<rect x="{330 + k * 150}" y="{y}" width="146" height="30" rx="3" fill="{"var(--panel-2)"}" stroke="{"var(--c-model)" if i == 1 else "var(--line)"}"/>')
            f.text(403 + k * 150, y + 20, v, "mono", "middle")
    f.text(403, 30, "誰（完整的 PC）", "sm", "middle").text(553, 30, "上次跳去哪", "sm", "middle")
    f.arrow((628, 89), (708, 89))
    f.box(710, 60, 300, 70, ("lbl", "IF 接著抓 80000000"), ("sm", "PC 相同，而且 BHT 說會跳"), kind="ref", center=True)
    f.text(20, 206, "80000104 也選到第 1 格，但是 PC 不同：當成沒見過，照 PC + 4 抓。它真的跳了，就把這一格蓋掉。", "sm")
    f.text(20, 236, "BHT 沒有記 PC，撞到就共用一個計數器。省電路，偶爾互相干擾：猜錯只是慢，不會算錯。", "key")
    return f


def report():
    """runs/step34/report.txt → [(程式, 三列的四種停頓, 三個 CPI, 三個猜對率)]。圖和章裡的輸出是同一份數字。"""
    out = []
    for line in (Path(__file__).resolve().parent.parent / "runs" / "step34" / "report.txt").read_text(encoding="utf-8").splitlines():
        words = line.split()
        if words[1:2] == ["預測"]:
            out.append((words[0], [], [], []))
        elif len(words) == 8:  # 預測器 CPI 資料 控制 排空 多週期 開頭 猜對
            out[-1][1].append([float(w) for w in words[2:6]])
            out[-1][2].append(words[1])
            out[-1][3].append(f"{float(words[7][:-1]):.0f}%")
    return out


def cpi():
    f = Fig(330, "三支程式在三種作法下的 CPI。迴圈多的 crc32 與 matmul 幾乎全部猜對，排序只對四分之三")
    data = report()
    parts = (("每條 1 個", "var(--ok)"), ("等值", "var(--bad)"), ("作廢", "var(--key)"), ("乘除法", "var(--c-host)"))
    for i, (n, c) in enumerate(parts):
        rect(f, 240 + i * 120, 8, 18, 18, c)
        f.text(266 + i * 120, 22, n, "sm")
    f.text(950, 22, "猜對", "sm", "middle")
    y, unit = 40, 400
    for name, rows, totals, hits in data:
        f.text(20, y + 46, name, "mono")
        for k, (row, label) in enumerate(zip(rows, ("不預測", "BHT", "+ BTB"))):
            x = 240
            f.text(180, y + 18 + k * 28, label, "sm", "middle")
            for (n, c), v in zip(parts, (1, row[0], row[1], row[3])):
                if v * unit > 3:
                    rect(f, x, y + k * 28, v * unit - 2, 23, c)
                x += v * unit
            f.text(882, y + 17 + k * 28, totals[k], "key" if k == 2 else "sm", "middle")
            f.text(950, y + 17 + k * 28, hits[k], "mono", "middle")
        y += 94
    return f
