#!/usr/bin/env python3
"""docs/_src/figs/step20_grids.py — 第 20 章的兩張「列 × 週期」圖（延遲線的輸出、<= 與 = 的對照）。

值是用延遲線的定義算出來的，不手填。改版面時改這裡、重跑，把輸出貼回 docs/_src/step20.html 的對應位置：
  python3 docs/_src/figs/step20_grids.py skew      圖 20.5
  python3 docs/_src/figs/step20_grids.py assign    圖 20.7
"""
import sys


def cell(x, y, w, h, text, cls="s-mono", stroke=None):
    st = f' style="stroke:{stroke}"' if stroke else ""
    return (f'  <rect class="s-box" x="{x}" y="{y}" width="{w}" height="{h}" rx="4"{st}/>\n'
            f'  <text class="{cls}" x="{x + w / 2:g}" y="{y + h / 2 + 4.5:g}" text-anchor="middle">{text}</text>\n')


def skew():
    """輸入 d[r] 在週期 t 是 10t + r + 1（和測試 RowRIsRCyclesLate 相同）；輸出是 r 個週期之前的輸入。"""
    N, T = 4, 7
    out = []
    for side, (x0, title) in enumerate(((20, "輸入 d[r]：同一個向量的 4 個元素同時進來"), (540, "輸出 q[r]：第 r 列晚 r 個週期，變成斜的"))):
        out.append(f'  <text class="s-lbl" x="{x0}" y="28">{title}</text>\n')
        for t in range(T):
            out.append(f'  <text class="s-sm" x="{x0 + 70 + t * 58 + 27}" y="56" text-anchor="middle">週期 {t}</text>\n')
        for r in range(N):
            y = 66 + r * 44
            out.append(f'  <text class="s-sm" x="{x0}" y="{y + 23}">第 {r} 列</text>\n')
            for t in range(T):
                src = t - (r if side else 0)
                v = 10 * src + r + 1 if src >= 0 else 0
                hot = src == 1
                out.append(cell(x0 + 70 + t * 58, y, 54, 36, v, "s-key" if hot else ("s-mono" if src >= 0 else "s-sm"),
                                "var(--key)" if hot else None))
    return "".join(out)


def assign():
    """第 3 列的三個正反器，四個上升緣；輸入依序是 a b c d。"""
    out = []
    ins = "abcd"
    for side, (x0, title, cls) in enumerate(((20, "stage[i] &lt;= stage[i-1]：右邊全部用舊值", "s-ok"),
                                             (540, "stage[i] = stage[i-1]：一個接一個、馬上生效", "s-bad"))):
        out.append(f'  <text class="{cls}" x="{x0}" y="28">{title}</text>\n')
        for i, h in enumerate(("輸入", "stage[0]", "stage[1]", "stage[2]＝輸出")):
            out.append(f'  <text class="s-sm" x="{x0 + 110 + i * 92 + 42}" y="56" text-anchor="middle">{h}</text>\n')
        st = ["0", "0", "0"]
        for k, v in enumerate(ins):
            if side == 0:
                st = [v] + st[:-1]
            else:
                st[0] = v
                for i in range(1, 3):
                    st[i] = st[i - 1]
            y = 66 + k * 44
            out.append(f'  <text class="s-sm" x="{x0}" y="{y + 23}">第 {k + 1} 個上升緣</text>\n')
            for i, x in enumerate([v] + st):
                hot = x == "a"
                out.append(cell(x0 + 110 + i * 92, y, 84, 36, x, "s-key" if hot else "s-mono", "var(--key)" if hot else None))
    return "".join(out)


if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.argv[1] not in ("skew", "assign"):
        sys.exit("用法：step20_grids.py skew|assign")
    sys.stdout.write({"skew": skew, "assign": assign}[sys.argv[1]]())
