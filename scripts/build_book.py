#!/usr/bin/env python3
"""scripts/build_book.py — 從 docs/_src/ 的模板產生 docs/*.html 教學章。

模板是一般的 HTML，裡面用 HTML 註解寫指令，建置時換成內容：

  <!--@@css@@-->      換成 <style>（docs/_src/book.css 全文）
  <!--@@js@@-->       換成 <script>（docs/_src/book.js 全文）
  <!--@@excerpt {...}@@-->  程式碼節錄，逐字從原始檔取行（JSON 參數見 render_excerpt）
  <!--@@ref {...}@@-->      內文引用某一行的行號，附 data-expect 讓 check_book.py 核對
  <!--@@run {...}@@-->      一條指令與它錄下來的實跑輸出（docs/_src/runs/ 底下的檔案）
  <!--@@cmd {...}@@-->      只有指令、沒有輸出
  <!--@@fig {...}@@-->      圖：docs/_src/figs/<章名>.py 裡同名的函式畫的（docs/_src/figs/svgkit.py，Step 21 起）

「章停在當時」：docs/_src/revs.json 記著每一章釘住的 commit（{"step01": "<hash>"}）。
有釘的章，節錄用 `git show <hash>:<路徑>` 取；沒釘的章（PR 進行中）讀工作目錄。

用法：
  scripts/build_book.py               建置全部章
  scripts/build_book.py step01        只建置一章
  scripts/build_book.py --freeze step01=<commit>   把一章釘到某個 commit 再建置

結束碼：0 = 成功、1 = 模板有錯（找不到行、JSON 壞掉）、2 = 用法錯誤。
"""

from __future__ import annotations

import html
import importlib
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "docs" / "_src"
OUT = ROOT / "docs"
REVS = SRC / "revs.json"

CIRCLED = "①②③④⑤⑥⑦⑧⑨⑩⑪⑫⑬⑭⑮⑯⑰⑱⑲⑳"
DIRECTIVE = re.compile(r"<!--@@(\w+)(?:\s+(\{.*?\}))?@@-->", re.S)


class TemplateError(Exception):
    pass


def load_revs() -> dict[str, str]:
    return json.loads(REVS.read_text(encoding="utf-8")) if REVS.exists() else {}


def read_source(path: str, rev: str | None) -> list[str]:
    """回傳原始檔的每一行（不含換行字元）。rev 為 None 時讀工作目錄。"""
    if rev is None:
        f = ROOT / path
        if not f.exists():
            raise TemplateError(f"找不到檔案：{path}")
        text = f.read_text(encoding="utf-8")
    else:
        r = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"],
                           capture_output=True, text=True)
        if r.returncode != 0:
            raise TemplateError(f"git show {rev}:{path} 失敗：{r.stderr.strip()}")
        text = r.stdout
    return text.split("\n")[:-1] if text.endswith("\n") else text.split("\n")


def find_line(lines: list[str], needle: str, start: int, path: str, nth: int = 1) -> int:
    """從 start（0 起算）往後找第 nth 個包含 needle 的行，回傳 0 起算的索引。

    needle 以 "re:" 開頭時當成正規表示式。頭尾是 `}` 這種到處都有的行時，
    用 start 限定從哪裡開始找，而不是拿整個檔案的第一個。
    """
    seen = 0
    for i in range(start, len(lines)):
        hit = (re.search(needle[3:], lines[i]) if needle.startswith("re:")
               else needle in lines[i])
        if hit:
            seen += 1
            if seen == nth:
                return i
    raise TemplateError(f"{path}：從第 {start + 1} 行之後找不到 {needle!r}")


def render_excerpt(args: dict, rev: str | None) -> str:
    """參數：src 路徑、from／to 頭尾行的內容（子字串或 re:）、hl 要強調的行（內容清單）、
    cap 說明、lang 語言名稱（只當標籤）、from_nth 第幾個符合的頭行（預設 1）。"""
    path = args["src"]
    lines = read_source(path, rev)
    a = find_line(lines, args["from"], 0, path, args.get("from_nth", 1))
    b = find_line(lines, args["to"], a, path, args.get("to_nth", 1)) if "to" in args else a
    hl_idx = set()
    for h in args.get("hl", []):
        hl_idx.add(find_line(lines, h, a, path))
    for i in hl_idx:
        if i > b:
            raise TemplateError(f"{path}：強調行 {i + 1} 在節錄範圍 {a + 1}–{b + 1} 之外")
    body = []
    for i in range(a, b + 1):
        cls = "ln hl" if i in hl_idx else "ln"
        body.append(f'<span class="{cls}" data-n="{i + 1}">{html.escape(lines[i])}</span>')
    cap = html.escape(args.get("cap", ""))
    lang = html.escape(args.get("lang", ""))
    rev_attr = rev or "WORKTREE"
    return (f'<figure class="code" data-src="{html.escape(path)}" data-start="{a + 1}" '
            f'data-end="{b + 1}" data-rev="{rev_attr}">'
            f'<figcaption><span class="src">{html.escape(path)}:{a + 1}–{b + 1}</span>'
            f'{" — " + cap if cap else ""}<span class="lang">{lang}</span></figcaption>'
            f'<pre><code>{"".join(body)}</code></pre></figure>')


def render_ref(args: dict, rev: str | None) -> str:
    """行號引用：{"src": 路徑, "text": 那一行的內容, "to": 範圍尾行（可省）, "after": 從哪行之後找,
    "label": 顯示文字（{n}、{m} 代入行號）, "svg": true 時輸出 <tspan>}。"""
    path, text = args["src"], args["text"]
    lines = read_source(path, rev)
    after = find_line(lines, args["after"], 0, path) if "after" in args else 0
    n = find_line(lines, text, after, path) + 1
    m = find_line(lines, args["to"], n - 1, path, args.get("to_nth", 1)) + 1 if "to" in args else n
    default = f"第 {n} 行" if m == n else f"第 {n}–{m} 行"
    label = args.get("label", default).replace("{n}", str(n)).replace("{m}", str(m))
    # SVG 裡用 <tspan>（HTML 標籤在 SVG 裡會讓整張圖變空白），內文用 <span>。
    tag = "tspan" if args.get("svg") else "span"
    cls = f' class="{args["cls"]}"' if "cls" in args else ("" if tag == "tspan" else ' class="lref"')
    return (f'<{tag}{cls} data-ref="{html.escape(path)}" data-line="{n}" '
            f'data-expect="{html.escape(text)}" data-rev="{rev or "WORKTREE"}">{html.escape(label)}</{tag}>')


def cmd_block(cmd: str, where: str) -> str:
    return (f'<div class="cmd"><div class="cmd-label">貼上執行 · {html.escape(where)}</div>'
            f'<pre><code>{html.escape(cmd)}</code></pre></div>')


def render_run(args: dict) -> str:
    """{"file": runs/ 底下的輸出檔, "cmd": 指令, "where": 在哪裡跑, "marks": {子字串: 編號},
    "label": 輸出塊的標籤}。輸出是錄好的檔案，不在建置時重跑（章停在當時）。"""
    out_path = SRC / "runs" / args["file"]
    if not out_path.exists():
        raise TemplateError(f"找不到錄下的輸出：{out_path.relative_to(ROOT)}")
    lines = out_path.read_text(encoding="utf-8").rstrip("\n").split("\n")
    marks = args.get("marks", {})
    used = set()
    rendered = []
    for line in lines:
        mark = ""
        for needle, num in marks.items():
            # "^文字" 表示「行首是這段文字」：避免標記落在引用了同一段文字的錯誤訊息上。
            hit = line.startswith(needle[1:]) if needle.startswith("^") else needle in line
            if hit and needle not in used:
                mark = f'<span class="mark">{CIRCLED[int(num) - 1]}</span>'
                used.add(needle)
                break
        rendered.append(f'<span class="ol">{html.escape(line)}{mark}</span>')
    missing = set(marks) - used
    if missing:
        raise TemplateError(f"{args['file']}：標記找不到對應的行：{sorted(missing)}")
    parts = []
    if args.get("cmd"):
        parts.append(cmd_block(args["cmd"], args.get("where", "repo 根目錄")))
    label = html.escape(args.get("label", "實跑輸出"))
    parts.append(f'<div class="out" data-run="{html.escape(args["file"])}">'
                 f'<div class="out-label">{label}</div><pre><code>{"".join(rendered)}</code></pre></div>')
    return "\n".join(parts)


def render_fig(args: dict, chapter: str) -> str:
    """{"name": 函式名, "no": 圖號（例如 "21.1"）, "cap": 圖說（可以有 HTML）}。沒有 no 時只放圖，不加圖說。"""
    figs = str(SRC / "figs")
    if figs not in sys.path:
        sys.path.insert(0, figs)
    sys.dont_write_bytecode = True  # 不要在 docs/_src/figs/ 留下 __pycache__
    try:
        fig = getattr(importlib.import_module(chapter), args["name"])()
    except Exception as e:  # 圖裡的 assert（數字對不上）、語法錯誤都要說得出是哪一張圖
        raise TemplateError(f"{chapter}：圖 {args['name']}：{type(e).__name__}：{e}")
    svg = fig.svg(f"{chapter}-{args['name']}")
    if "no" not in args:
        return f'<figure class="fig">\n{svg}\n</figure>'
    return (f'<figure class="fig" id="fig-{args["no"].replace(".", "-")}">\n{svg}\n'
            f'<figcaption>圖 {args["no"]}　{args["cap"]}</figcaption>\n</figure>')


def build_chapter(name: str, revs: dict[str, str]) -> str:
    tpl = (SRC / f"{name}.html").read_text(encoding="utf-8")
    rev = revs.get(name)
    css = (SRC / "book.css").read_text(encoding="utf-8")
    js = (SRC / "book.js").read_text(encoding="utf-8")

    def sub(m: re.Match) -> str:
        kind, raw = m.group(1), m.group(2)
        try:
            args = json.loads(raw) if raw else {}
        except json.JSONDecodeError as e:
            raise TemplateError(f"{name}：@@{kind} 的 JSON 壞掉：{e}：{raw[:80]}")
        if kind == "css":
            return f"<style>\n{css}</style>"
        if kind == "js":
            return f"<script>\n{js}</script>"
        if kind == "excerpt":
            return render_excerpt(args, rev)
        if kind == "ref":
            return render_ref(args, rev)
        if kind == "run":
            return render_run(args)
        if kind == "fig":
            return render_fig(args, name)
        if kind == "cmd":
            return cmd_block(args["cmd"], args.get("where", "repo 根目錄"))
        raise TemplateError(f"{name}：不認得的指令 @@{kind}")

    return DIRECTIVE.sub(sub, tpl)


def main(argv: list[str]) -> int:
    revs = load_revs()
    freeze = False
    names: list[str] = []
    it = iter(argv)
    for a in it:
        if a == "--freeze":
            spec = next(it, "")
            if "=" not in spec:
                print("用法：--freeze stepNN=<commit>", file=sys.stderr)
                return 2
            ch, commit = spec.split("=", 1)
            full = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--verify", commit + "^{commit}"],
                                  capture_output=True, text=True)
            if full.returncode != 0:
                print(f"不是 commit：{commit}", file=sys.stderr)
                return 2
            revs[ch] = full.stdout.strip()
            freeze = True
            names.append(ch)
        elif a.startswith("-"):
            print(__doc__, file=sys.stderr)
            return 2
        else:
            names.append(a)
    if not names:
        names = sorted(p.stem for p in SRC.glob("*.html"))
    # 先全部建置成功，才寫檔與更新 revs.json：釘到一個建不出來的 commit 時，什麼都不改。
    try:
        built = {n: build_chapter(n, revs) for n in names}
    except (TemplateError, KeyError, FileNotFoundError) as e:
        print(f"錯誤：{e}", file=sys.stderr)
        return 1
    for n, text in built.items():
        (OUT / f"{n}.html").write_text(text, encoding="utf-8")
        print(f"建置 docs/{n}.html（{'釘在 ' + revs[n][:10] if n in revs else '工作目錄'}）")
    if freeze:
        REVS.write_text(json.dumps(revs, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
