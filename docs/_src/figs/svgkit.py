"""docs/_src/figs/svgkit.py — 畫教學章的圖用的小工具（Step 21 起）。

每一章的圖寫在 docs/_src/figs/stepNN.py：每個函式回傳一個 Fig，名字就是圖的名字。模板裡寫
  <!--@@fig {"name": "函式名", "no": "21.1", "cap": "圖說"}@@-->
build_book.py 就會呼叫它、包成 <figure>。座標單位是 px，寬度固定 1040（和頁面同寬）。

方塊裡的字放不下時直接報錯（FigError）：不要等到用眼睛看圖才發現字溢出方框。字寬是估的：
中日韓文字與全形標點算 1 個字高，等寬字型算 0.6，其他算 0.56。
"""
from __future__ import annotations

import html
import unicodedata

WIDTH = 1040
SIZE = {"lbl": 15, "sm": 12.5, "mono": 12.5, "key": 12.5, "ok": 12.5, "bad": 12.5}


class FigError(Exception):
    pass


def text_width(s: str, cls: str) -> float:
    unit = 0.6 if cls == "mono" else 0.56
    return SIZE[cls] * sum(1.0 if unicodedata.east_asian_width(c) in "WF" else unit for c in s)


class Fig:
    def __init__(self, height: int, label: str):
        self.h, self.label, self.items, self.arrows = height, label, [], False

    def text(self, x, y, s, cls="sm", anchor="start"):
        """一行字；y 是基線。cls：lbl 標題、sm 說明、mono 程式、key／ok／bad 強調。"""
        w = text_width(s, cls)
        left = x if anchor == "start" else x - w / 2 if anchor == "middle" else x - w
        if left < 0 or left + w > WIDTH or not 0 < y <= self.h:
            raise FigError(f"字超出圖的範圍：{s!r}（x {left:.0f}–{left + w:.0f}、y {y}，圖 {WIDTH}×{self.h}）")
        a = "" if anchor == "start" else f' text-anchor="{anchor}"'
        self.items.append(f'<text class="s-{cls}" x="{x:g}" y="{y:g}"{a}>{html.escape(s, quote=False)}</text>')
        return self

    def box(self, x, y, w, h, *lines, kind="", center=False, stroke=None, pad=14):
        """方塊。lines 每一個是 (cls, 字)；由上往下排，整組在方塊裡垂直置中。kind：model npu ref tool host guest。"""
        if x < 0 or y < 0 or x + w > WIDTH or y + h > self.h:
            raise FigError(f"方塊超出圖的範圍：{lines}")
        st = f' style="stroke:var(--{stroke})"' if stroke else ""
        self.items.append(f'<rect class="s-box{" " + kind if kind else ""}" x="{x:g}" y="{y:g}" width="{w:g}" '
                          f'height="{h:g}" rx="6"{st}/>')
        gaps = [22 if c == "lbl" else 19 for c, _ in lines]
        total = sum(gaps)
        if total > h + 4:
            raise FigError(f"方塊太矮（要 {total}，只有 {h}）：{lines}")
        at = y + (h - total) / 2
        for (cls, s), g in zip(lines, gaps):
            if text_width(s, cls) > w - (8 if center else pad + 4):
                raise FigError(f"字溢出方塊（要 {text_width(s, cls):.0f}，方塊寬 {w}）：{s!r}")
            at += g
            self.text(x + w / 2 if center else x + pad, at - 6, s, cls, "middle" if center else "start")
        return self

    def arrow(self, *pts, dash=False, head=True):
        """折線箭頭：arrow((x1, y1), (x2, y2), …)。"""
        self.arrows = self.arrows or head
        d = "M" + " L".join(f"{x:g} {y:g}" for x, y in pts)
        end = ' marker-end="url(#ID)"' if head else ""
        self.items.append(f'<path class="{"s-dash" if dash else "s-arrow"}" d="{d}"{end}/>')
        return self

    def line(self, *pts, dash=False):
        return self.arrow(*pts, dash=dash, head=False)

    def grid(self, x, y, rows, cw=54, ch=32, gap=4, cols=None, names=None, name_w=70, hot=(), dim=(), ok=(), bad=()):
        """表格圖：rows 是二維的字；cols 欄名、names 列名；hot／dim／ok／bad 是 (列, 欄) 的集合。"""
        x0 = x + (name_w if names else 0)
        y0 = y + (24 if cols else 0)
        for j, c in enumerate(cols or ()):
            self.text(x0 + j * (cw + gap) + cw / 2, y + 14, str(c), "sm", "middle")
        for i, row in enumerate(rows):
            if names:
                self.text(x, y0 + i * (ch + gap) + ch / 2 + 4.5, str(names[i]), "sm")
            for j, v in enumerate(row):
                if v is None:
                    continue
                at = (i, j)
                cls, stroke = ("key", "key") if at in hot else ("ok", "ok") if at in ok else ("bad", "bad") if at in bad \
                    else ("sm", None) if at in dim else ("mono", None)
                self.box(x0 + j * (cw + gap), y0 + i * (ch + gap), cw, ch, stroke=stroke)
                if text_width(str(v), cls) > cw - 4:
                    raise FigError(f"格子太窄：{v!r}")
                self.text(x0 + j * (cw + gap) + cw / 2, y0 + i * (ch + gap) + ch / 2 + 4.5, str(v), cls, "middle")
        return self

    def raw(self, s):
        self.items.append(s)
        return self

    def svg(self, uid: str) -> str:
        defs = (f'<defs><marker id="{uid}" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" '
                f'orient="auto"><path d="M0,0 L10,5 L0,10 z" fill="#8b95a3"/></marker></defs>\n  ') if self.arrows else ""
        body = "\n  ".join(self.items).replace("url(#ID)", f"url(#{uid})")
        return (f'<svg viewBox="0 0 {WIDTH} {self.h}" role="img" aria-label="{html.escape(self.label)}">\n  '
                f'{defs}{body}\n</svg>')
