#!/usr/bin/env python3
"""scripts/check_book.py — 教學章（docs/*.html）的全書驗收。

檢查：
  1. 每個 HTML 以 </html> 結尾。
  2. 本機連結（href）指到的檔案存在；帶 #錨點 的，目標檔裡有那個 id。
  3. 章節鏈：照 index.html 裡卡片（a.card）的連結順序，相鄰兩章互相連結各 >= 2 處（頂部＋底部），
     每章連回 index.html >= 2 處。
  4. 程式碼節錄：<figure class="code" data-src data-start data-rev> 的每一行，
     和原始檔在 data-rev（commit 或 WORKTREE）的那一行逐字相同。
  5. 行號引用：<span data-ref data-line data-expect>（也認 SVG 的 <tspan>）那一行包含 data-expect。
  6. SVG：有 viewBox、role="img"、aria-label；每個 <text> 有 fill（屬性、style，或 book.css 裡有 fill 的
     s-* class）；圖內不得出現 <b> <code> <span> 這類 HTML-only 標籤。
  7. docs/_src/ 的模板重建結果和 docs/*.html 相同（沒有忘記重建）。

用法：scripts/check_book.py [DOCS_DIR]      （預設 docs/）
結束碼：0 = 全過、1 = 有問題、2 = 無法量測（目錄或 git 不在）。
"""

from __future__ import annotations

import re
import subprocess
import sys
from html.parser import HTMLParser
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HTML_ONLY_IN_SVG = {"b", "i", "code", "span", "div", "p", "br", "strong", "em"}


class Page(HTMLParser):
    """收集一頁裡要檢查的東西。"""

    def __init__(self) -> None:
        super().__init__(convert_charrefs=True)
        self.ids: set[str] = set()
        self.links: list[str] = []
        self.cards: list[str] = []
        self.excerpts: list[dict] = []  # {attrs, lines}
        self.refs: list[dict] = []
        self.svg_problems: list[str] = []
        self._in_excerpt: dict | None = None
        self._in_ln: list[str] | None = None
        self._svg_depth = 0
        self._svg_count = 0

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if "id" in a:
            self.ids.add(a["id"])
        if tag == "a" and "href" in a:
            self.links.append(a["href"])
            if "card" in (a.get("class") or "").split():
                self.cards.append(a["href"])
        if tag == "figure" and "code" in (a.get("class") or "").split() and "data-src" in a:
            self._in_excerpt = {"attrs": a, "lines": []}
        if self._in_excerpt is not None and tag == "span" and "ln" in (a.get("class") or "").split():
            self._in_ln = []
            self._ln_n = a.get("data-n")
        if tag in ("span", "tspan") and "data-ref" in a:
            self.refs.append(a)
        if tag == "svg":
            self._svg_depth += 1
            self._svg_count += 1
            label = f"第 {self._svg_count} 張 SVG"
            for need in ("viewbox", "role", "aria-label"):
                if need not in {k.lower() for k in a}:
                    self.svg_problems.append(f"{label} 缺 {need}")
        elif self._svg_depth:
            if tag in HTML_ONLY_IN_SVG:
                self.svg_problems.append(f"第 {self._svg_count} 張 SVG 裡有 HTML 標籤 <{tag}>")
            if tag == "text":
                self._check_text_fill(a)

    def _check_text_fill(self, a):
        if "fill" in a or "fill" in (a.get("style") or ""):
            return
        classes = (a.get("class") or "").split()
        if not any(c in FILL_CLASSES for c in classes):
            self.svg_problems.append(
                f"第 {self._svg_count} 張 SVG 的 <text class=\"{a.get('class', '')}\"> 沒有 fill")

    def handle_endtag(self, tag):
        if tag == "span" and self._in_ln is not None:
            self._in_excerpt["lines"].append((self._ln_n, "".join(self._in_ln)))
            self._in_ln = None
        if tag == "figure" and self._in_excerpt is not None:
            self.excerpts.append(self._in_excerpt)
            self._in_excerpt = None
        if tag == "svg":
            self._svg_depth -= 1

    def handle_data(self, data):
        if self._in_ln is not None:
            self._in_ln.append(data)


def css_fill_classes() -> set[str]:
    """book.css 裡有設定 fill 的 class（s-box、s-lbl…）。"""
    css = (ROOT / "docs" / "_src" / "book.css").read_text(encoding="utf-8")
    found = set()
    for m in re.finditer(r"([^{}]+)\{([^}]*)\}", css):
        if re.search(r"(^|;|\s)fill\s*:", m.group(2)):
            found.update(re.findall(r"\.([A-Za-z0-9_-]+)", m.group(1)))
    return found


FILL_CLASSES: set[str] = set()


def source_lines(path: str, rev: str, cache: dict) -> list[str] | None:
    key = (path, rev)
    if key not in cache:
        if rev == "WORKTREE":
            f = ROOT / path
            text = f.read_text(encoding="utf-8") if f.exists() else None
        else:
            r = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"],
                               capture_output=True, text=True)
            text = r.stdout if r.returncode == 0 else None
        cache[key] = None if text is None else text.split("\n")
    return cache[key]


def main(argv: list[str]) -> int:
    docs = Path(argv[0]).resolve() if argv else ROOT / "docs"
    if not docs.is_dir():
        print(f"無法量測：找不到目錄 {docs}", file=sys.stderr)
        return 2
    if subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--git-dir"], capture_output=True).returncode != 0:
        print("無法量測：git 不能用或不在 git repo 裡（節錄要用 git show 取釘住的版本）", file=sys.stderr)
        return 2
    global FILL_CLASSES
    FILL_CLASSES = css_fill_classes()
    problems: list[str] = []
    pages: dict[str, Page] = {}
    for f in sorted(docs.glob("*.html")):
        text = f.read_text(encoding="utf-8")
        if not text.rstrip().endswith("</html>"):
            problems.append(f"{f.name}：不是以 </html> 結尾")
        p = Page()
        p.feed(text)
        pages[f.name] = p

    # 2. 連結
    for name, p in pages.items():
        for href in p.links:
            if re.match(r"^[a-z]+:", href) or href.startswith("//"):
                continue  # 外部連結（https:、mailto:）不檢查
            target, _, anchor = href.partition("#")
            tfile = name if target == "" else target
            tpath = (docs / tfile)
            if not tpath.exists():
                problems.append(f"{name}：死鏈 {href}")
                continue
            if anchor and tfile.endswith(".html"):
                tp = pages.get(Path(tfile).name)
                if tp is not None and anchor not in tp.ids:
                    problems.append(f"{name}：錨點不存在 {href}")

    # 3. 章節鏈
    index = pages.get("index.html")
    chain: list[str] = []
    if index is None:
        problems.append("缺 index.html")
    else:
        chain = [c for c in index.cards if c.endswith(".html")]
        for c in chain:
            if c not in pages:
                problems.append(f"index.html 的卡片連到不存在的章：{c}")
        for c in chain:
            if c in pages and pages[c].links.count("index.html") < 2:
                problems.append(f"{c}：連回 index.html 的連結少於 2 處")
        for prev, nxt in zip(chain, chain[1:]):
            if prev in pages and pages[prev].links.count(nxt) < 2:
                problems.append(f"{prev}：連到下一章 {nxt} 的連結少於 2 處（頂部＋底部）")
            if nxt in pages and pages[nxt].links.count(prev) < 2:
                problems.append(f"{nxt}：連到上一章 {prev} 的連結少於 2 處（頂部＋底部）")

    # 4. 節錄逐字比對、5. 行號引用
    cache: dict = {}
    n_lines = 0
    for name, p in pages.items():
        for ex in p.excerpts:
            a = ex["attrs"]
            src, rev = a["data-src"], a.get("data-rev", "WORKTREE")
            lines = source_lines(src, rev, cache)
            if lines is None:
                problems.append(f"{name}：讀不到 {src}@{rev}")
                continue
            for n, got in ex["lines"]:
                i = int(n) - 1
                want = lines[i] if 0 <= i < len(lines) else None
                n_lines += 1
                if got != want:
                    problems.append(f"{name}：{src}:{n}@{rev[:10]} 不一致\n    章：{got!r}\n    檔：{want!r}")
        for r in p.refs:
            src, rev = r["data-ref"], r.get("data-rev", "WORKTREE")
            lines = source_lines(src, rev, cache)
            n = int(r.get("data-line", "0"))
            expect = r.get("data-expect", "")  # HTMLParser 已經把屬性裡的 &amp; 等解碼過
            if lines is None or not (1 <= n <= len(lines)) or expect not in lines[n - 1]:
                problems.append(f"{name}：行號引用 {src}:{n} 不含 {expect!r}")

    # 6. SVG
    for name, p in pages.items():
        problems.extend(f"{name}：{s}" for s in p.svg_problems)

    # 7. 模板重建結果一致
    sys.path.insert(0, str(ROOT / "scripts"))
    sys.dont_write_bytecode = True  # 不要在 scripts/ 留下 __pycache__
    import build_book  # noqa: E402

    revs = build_book.load_revs()
    for tpl in sorted((ROOT / "docs" / "_src").glob("*.html")):
        out = docs / f"{tpl.stem}.html"
        try:
            want = build_book.build_chapter(tpl.stem, revs)
        except build_book.TemplateError as e:
            problems.append(f"{tpl.name}：模板錯誤：{e}")
            continue
        if not out.exists() or out.read_text(encoding="utf-8") != want:
            problems.append(f"docs/{tpl.stem}.html 和模板重建的結果不同（忘了跑 scripts/build_book.py？）")

    print(f"檢查 {len(pages)} 頁、章節鏈 {len(chain)} 章、節錄 {n_lines} 行")
    if problems:
        for s in problems:
            print("FAIL  " + s)
        return 1
    print("PASS  全書檢查通過")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
