#!/usr/bin/env python3
"""scripts/render_svgs.py — 把一章裡的每張 inline SVG 抽出來、套上 book.css 解析後的樣式，用 rsvg-convert 轉成 PNG。

沒有瀏覽器時用來看圖有沒有字溢出方框、顏色對不對（整頁版面仍要在瀏覽器裡看）。
需要：sudo apt install librsvg2-bin fonts-noto-cjk
用法：scripts/render_svgs.py <chapter.html> <book.css> <輸出目錄>"""
import re, subprocess, sys
from pathlib import Path
html_path, css_path, out = map(Path, sys.argv[1:4])
out.mkdir(parents=True, exist_ok=True)
css = css_path.read_text(encoding="utf-8")
vars_ = dict(re.findall(r"--([\w-]+):\s*([^;]+);", css))
def resolve(v):
    for _ in range(5):
        v = re.sub(r"var\(--([\w-]+)\)", lambda m: vars_[m.group(1)].strip(), v)
    return v
rules = []
for sel, body in re.findall(r"([^{}]+)\{([^}]*)\}", css):
    sel = sel.strip()
    if re.search(r"\.s-", sel) and not sel.startswith("figure"):
        rules.append(f"{sel} {{{resolve(body)}}}")
style = "<style>text{font-family:'Noto Sans CJK TC',sans-serif}" + "\n".join(rules).replace('var(--sans)', "'Noto Sans CJK TC'").replace('var(--mono)', "'DejaVu Sans Mono','Noto Sans CJK TC'") + "</style>"
style = resolve(style)
doc = html_path.read_text(encoding="utf-8")
for i, svg in enumerate(re.findall(r"<svg.*?</svg>", doc, re.S), 1):
    svg = resolve(svg)  # 圖裡的 style="stroke:var(--bad)" 也要換成實際顏色
    svg = re.sub(r"<svg ", '<svg xmlns="http://www.w3.org/2000/svg" ', svg, count=1)
    svg = svg.replace(">", ">" + f'<rect width="100%" height="100%" fill="#161b22"/>' + style, 1)
    f = out / f"fig{i}.svg"
    f.write_text(svg, encoding="utf-8")
    subprocess.run(["rsvg-convert", "-w", "1040", "-o", str(out / f"fig{i}.png"), str(f)], check=True)
    print(out / f"fig{i}.png")
