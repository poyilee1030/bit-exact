"""docs/_src/figs/pipechart.py — 把管線圖畫成 SVG（Step 31 起的章共用）。一列一條指令、一欄一個週期。"""
from svgkit import Fig

STAGES = ("IF", "ID", "EX", "MEM", "WB")
COLOR = {"IF": "var(--c-ref)", "ID": "var(--c-host)", "EX": "var(--c-model)", "MEM": "var(--c-guest)", "WB": "var(--ok)"}


def chart(f: Fig, x, y, rows, cw=52, ch=30, name_w=190, cycles=None):
    """rows：[(名字, (IF, ID, EX, MEM, WB)) 或 (名字, 五個週期, "作廢")]；五個數字是第一次進那一級的週期。
    停著的格子顏色淡、用虛線框。作廢的：名字後面標出來，只畫到被作廢為止（用 0 表示沒走到）。回傳 (格子左上角的函式)。"""
    last = cycles or max(max(r[1]) for r in rows)
    pos = lambda c, i: (x + name_w + (c - 1) * cw, y + 22 + i * (ch + 6))  # noqa: E731
    f.text(x, y + 12, "週期", "sm")
    for c in range(1, last + 1):
        f.text(pos(c, 0)[0] + cw / 2 - 2, y + 12, str(c), "mono", "middle")
    for i, (name, at, *dead) in enumerate(rows):
        f.text(x, pos(1, i)[1] + ch / 2 + 5, name, "mono")
        ends = [*at[1:], at[4] + 1]
        for s, a, b in zip(STAGES, at, ends):
            if not a:
                continue
            for c in range(a, b if b else a + 1):
                px, py = pos(c, i)
                stay = c + 1 < b if b else False
                op = 0.12 if stay or dead else 0.45
                dash = ' stroke-dasharray="4 3"' if stay or dead else ""
                f.raw(f'<rect x="{px:g}" y="{py:g}" width="{cw - 4}" height="{ch}" rx="4" fill="{COLOR[s]}" fill-opacity="{op}" '
                      f'stroke="{COLOR[s]}" stroke-width="1.2"{dash}/>')
                f.text(px + cw / 2 - 2, py + ch / 2 + 5, s, "mono", "middle")
        if dead:
            px, py = pos(max(at) + 1, i)
            f.text(px + 6, py + ch / 2 + 5, dead[0], "bad")
    return pos
