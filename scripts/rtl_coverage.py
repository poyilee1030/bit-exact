#!/usr/bin/env python3
"""scripts/rtl_coverage.py — RTL 的覆蓋率：讀 Verilator 的計數檔，和入庫的理由對帳（Step 29）。

用法：scripts/rtl_coverage.py --set 名字 <.dat 檔…> [--set …] [--reasons spec/rtl_coverage.toml]
                              [--floor spec/coverage_floor.toml]

三種覆蓋率分開數：
  行      每一個分支（always、if、case 的每一支）跑過沒有
  翻轉    每個訊號的每個位元，0→1 與 1→0 各發生過沒有
  情況    covergroup 的每一格（rtl/cov/）
同一個模組被用了好幾份（例如 requant 有 8 份），任何一份碰到就算：要問的是「這段程式測過沒有」。
只算設計本身：rtl/sva、rtl/cov 與 Verilator 自己的檔案不算（covergroup 除外）。

--reasons 逐條說明「為什麼不會發生」。對帳是雙向的：沒碰到、又沒有理由 → 缺口；理由說不會發生的卻發生了 → 理由錯了。
--floor 和下限比（Step 30）：「行」「翻轉」「情況」每一欄碰到幾個。
結束碼：0 = 每個洞都有理由、1 = 有缺口、理由錯了或低於下限、2 = 檔案讀不懂。
"""
import argparse
import functools
import re
import sys
import tomllib
from collections import Counter, defaultdict, namedtuple
from pathlib import Path
from unicodedata import east_asian_width

sys.path.insert(0, str(Path(__file__).resolve().parent))
import coverage_floor  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
KINDS = {"line": "行", "toggle": "翻轉", "covergroup": "情況"}
RECORD = re.compile(r"^C '(.*)' (\d+)$")


class Bad(Exception):
    pass


Reason = namedtuple("Reason", "kind file name bits item edge constant why")


@functools.lru_cache(maxsize=None)
def source(path):
    return Path(path).read_text(encoding="utf-8").splitlines()


def source_line(path, n):
    try:
        return source(path)[n - 1].strip()
    except (OSError, IndexError):
        raise Bad(f"計數檔說的 {path}:{n} 不存在：RTL 改過了，要重新量") from None


def read(path):
    """一個計數檔 → Counter：(種類, 檔名, 名字) → 次數。"""
    hits = Counter()
    try:
        lines = Path(path).read_text(encoding="utf-8").splitlines()
    except (OSError, UnicodeDecodeError) as e:
        raise Bad(f"{path}：{e}") from None
    if not lines or not lines[0].startswith("# SystemC::Coverage"):
        raise Bad(f"{path}：不是 Verilator 的覆蓋率檔")
    for line in lines[1:]:
        m = RECORD.match(line)
        if not m:
            raise Bad(f"{path}：看不懂這一行：{line[:80]!r}")
        # 一筆是「\x01欄位\x02值」接起來的。
        f = dict(part.split("\x02", 1) for part in m[1].split("\x01") if "\x02" in part)
        kind, where = f.get("t"), Path(f.get("f", ""))
        if kind not in KINDS:
            raise Bad(f"{path}：不認得的種類 {kind!r}")
        if kind == "covergroup":
            key = (kind, where.name, re.sub(r"#\(\d+\)|auto_", "", f["h"]))  # npu_core_cov#(8).… → npu_core_cov.…
        elif where.parent.name != "rtl":
            continue
        elif kind == "line":
            # 名字帶著原始碼那一行：理由用它來認，檔案上面加了幾行也不會認錯。
            key = (kind, where.name, f"第 {f['l']} 行第 {f['n']} 欄（{f['o']}）：{source_line(where, int(f['l']))}")
        else:
            key = (kind, where.name, f["o"])
        hits[key] += int(m[2])
    return hits


def load_reasons(path):
    """理由檔 → Reason 的串列。"""
    try:
        doc = tomllib.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, tomllib.TOMLDecodeError) as e:
        raise Bad(f"{path}：{e}") from None
    out = []
    for r in doc.get("never", []):
        if not {"kind", "name", "why"} <= set(r) or set(r) - {"kind", "file", "name", "bits", "item", "edge", "constant", "why"} or not r["why"].strip():
            raise Bad(f"{path}：每一條要有 kind、name、why；可以有 file、bits、item、edge、constant：{r}")
        if r["kind"] not in KINDS:
            raise Bad(f"{path}：kind 要是 {'、'.join(KINDS)}：{r}")
        try:
            out.append(Reason(r["kind"], re.compile(r.get("file", ".*")), re.compile(r["name"]), numbers(r.get("bits")), numbers(r.get("item")),
                              r.get("edge"), r.get("constant", False), r["why"]))
        except (ValueError, re.error) as e:
            raise Bad(f"{path}：看不懂（bits、item 要寫成 0-2 或 0,1,13）：{r}：{e}") from None
    return out


def numbers(text):
    """'0-2,13' → {0, 1, 2, 13}；沒寫是 None（全部）。"""
    if text is None:
        return None
    return {n for part in str(text).split(",") for lo, _, hi in [part.partition("-")] for n in range(int(lo), int(hi or lo) + 1)}


def split_toggle(name):
    """'g_byte[3].pos[14]:0->1' → ('g_byte.pos', 3, 14, '0->1')：訊號、陣列的第幾個、位元、方向。"""
    signal, _, edge = name.rpartition(":")
    m = re.match(r"^(.*?)(?:\[(\d+)\])?$", signal)
    item = re.search(r"\[(\d+)\]", m[1])
    return re.sub(r"\[\d+\]", "", m[1]), int(item[1]) if item else None, int(m[2]) if m[2] else None, edge


def matches(r, key):
    kind, file, name = key
    if kind != r.kind or not r.file.fullmatch(file):
        return False
    if kind != "toggle":
        return r.name.fullmatch(name) is not None
    signal, item, bit, way = split_toggle(name)
    return (r.name.fullmatch(signal) is not None and (r.bits is None or bit in r.bits) and (r.item is None or item in r.item)
            and r.edge in (None, way))


def settled(r, key):
    """常數接上電路的那一刻，是 1 的位元會從 0 變成 1 一次：這不算「理由錯了」。"""
    return r.constant and key[2].endswith("0->1")


def ranges(bits):
    """{0,1,2,13} → '0-2,13'。"""
    out, run = [], []
    for b in [*sorted(bits), None]:
        if run and b != run[-1] + 1:
            out.append(str(run[0]) if len(run) == 1 else f"{run[0]}-{run[-1]}")
            run = []
        run.append(b)
    return ",".join(out)


def summary(keys, everything):
    """一串點 → 給人看的行。翻轉照訊號合起來；陣列只有一部分沒碰到時，寫出是第幾個。"""
    out, points, items = [], defaultdict(lambda: defaultdict(set)), defaultdict(set)
    for kind, file, name in sorted(keys):
        if kind == "toggle":
            signal, item, bit, edge = split_toggle(name)
            points[file, signal][item].add((bit, edge))
        else:
            out.append(f"{KINDS[kind]}｜{file}｜{name}")
    for kind, file, name in everything:
        if kind == "toggle":
            signal, item, *_ = split_toggle(name)
            items[file, signal].add(item)
    for (file, signal), per_item in sorted(points.items()):
        same = defaultdict(set)
        for item, p in per_item.items():
            same[frozenset(p)].add(item)
        for p, who in same.items():
            index = "" if who == items[file, signal] else f"[{ranges(who)}]"
            rise, fall = ({b for b, e in p if e == edge} for edge in ("0->1", "1->0"))
            for what, bits in (("", rise & fall), ("（只缺 0→1）", rise - fall), ("（只缺 1→0）", fall - rise)):
                if bits:
                    out.append(f"翻轉｜{file}｜{signal}{index}" + ("" if bits == {None} else f" 位元 {ranges(bits - {None})}") + what)
    return out


def pad(s, n):
    return s + " " * (n - sum(2 if east_asian_width(ch) in "WF" else 1 for ch in s))


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--set", action="append", nargs="+", required=True, metavar="名字 檔案")
    ap.add_argument("--reasons", default=str(ROOT / "spec" / "rtl_coverage.toml"))
    ap.add_argument("--floor")
    args = ap.parse_args(argv)
    try:
        if any(len(s) < 2 for s in args.set):
            raise Bad("--set 後面要有名字和至少一個檔案")
        columns = [(s[0], sum((read(p) for p in s[1:]), Counter()), {k for p in s[1:] for k in read(p)}) for s in args.set]
        reasons = load_reasons(args.reasons)
    except Bad as e:
        print(f"無法計算：{e}", file=sys.stderr)
        return 2
    total = set().union(*(keys for _, _, keys in columns))
    merged = sum((c for _, c, _ in columns), Counter())
    why = {k: next((r for r in reasons if matches(r, k)), None) for k in total}
    excused = {k for k in total if why[k] and not merged[k]}
    wrong = {k for k in total if why[k] and merged[k] and not settled(why[k], k)}
    unused = [r for r in reasons if not any(why[k] is r for k in total)]
    holes = {k for k in total if not merged[k] and not why[k]}

    shown = columns + ([("合併", merged, total)] if len(columns) > 1 else [])
    print("".join([pad("", 8), pad("總數", 8), pad("不會發生", 10), *(pad(n, 18) for n, _, _ in shown)]).rstrip())
    for kind, title in KINDS.items():
        keys = {k for k in total if k[0] == kind}
        real = keys - excused
        cells = [f"{sum(c[k] > 0 for k in real)}（{100 * sum(c[k] > 0 for k in real) / max(1, len(real)):.1f}%）" for _, c, _ in shown]
        print("".join([pad(title, 8), pad(str(len(keys)), 8), pad(str(len(keys & excused)), 10), *(pad(x, 18) for x in cells)]).rstrip())
    print(f"不會發生的 {len(excused)} 個，理由 {len(reasons)} 條（{Path(args.reasons).name}）")
    print(f"沒碰到、也沒有理由：{len(holes)} 個")
    for line in summary(holes, total):
        print("  " + line)
    if wrong:
        print(f"理由說不會發生，卻發生了：{len(wrong)} 個")
        for line in summary(wrong, total):
            print("  " + line)
    for r in unused:
        print(f"理由對不到任何東西：{r.name.pattern}（{r.why}）")
    low = False
    if args.floor:
        got = {f"{title}：{n}": sum(v > 0 for k, v in c.items() if k[0] == kind) for kind, title in KINDS.items() for n, c, _ in shown}
        try:
            low, lines = coverage_floor.check(args.floor, "rtl", got)
        except coverage_floor.FloorError as e:
            print(f"下限檔有錯：{e}", file=sys.stderr)
            return 2
        print("\n".join(lines))
    return 1 if holes or wrong or unused or low else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
