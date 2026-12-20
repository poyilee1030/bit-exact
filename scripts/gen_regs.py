#!/usr/bin/env python3
"""scripts/gen_regs.py — 由暫存器描述檔（TOML）產生 C 與 C++ 共用的標頭檔。

用法：scripts/gen_regs.py <描述檔.toml> <輸出.h> [--check]

描述檔的格式見 spec/npu_regs.toml 開頭的說明。產生的標頭只有 #define（C 與 C++ 都能用，韌體也能用）：
  <BLOCK>_BASE_ADDR、<BLOCK>_SIZE
  <BLOCK>_<REG>_OFFSET、_RESET、_RW_MASK、_RO_MASK、_W1C_MASK、_W1P_MASK
  <BLOCK>_<REG>_<FIELD>_SHIFT、_MASK、_WIDTH
  <BLOCK>_<ENUM>_<VALUE>
  <BLOCK>_REGISTER_LIST(X)：X(名字, 位址, 重置值, rw 遮罩, w1c 遮罩, w1p 遮罩)，每個暫存器一次（照位址排）
描述檔有錯時不寫檔，說出是哪一個暫存器、哪一個欄位，結束碼 1。
--check：產生到記憶體裡，和現有的檔案比；相同 0、不同 1，不寫檔。
"""
import re
import sys
import tomllib
from pathlib import Path

ACCESS = ("ro", "rw", "w1c", "w1p")
IDENT = re.compile(r"^[A-Z][A-Z0-9_]*$")


class SpecError(Exception):
    pass


def check_name(kind, name, seen):
    if not isinstance(name, str) or not IDENT.match(name):
        raise SpecError(f"{kind}的名字 {name!r} 不合法：要是大寫英文、數字、底線，英文開頭")
    if name in seen:
        raise SpecError(f"{kind}的名字 {name} 重複")
    seen.add(name)


def need_int(where, key, v, lo, hi):
    if not isinstance(v, int) or isinstance(v, bool) or not lo <= v <= hi:
        raise SpecError(f"{where}：{key} = {v!r}，要是 {lo}–{hi} 的整數")
    return v


def tables(where, key, v):
    """TOML 的 [[x]] 或 x = [ {…}, … ]：要是一串表格。寫成 [x] 或放了數字時，說出是哪一個。"""
    if not isinstance(v, list) or not all(isinstance(t, dict) for t in v):
        raise SpecError(f"{where}：{key} 要是一串表格（[[{key}]] 或 {key} = [ {{…}}, … ]）")
    return v


def check_desc(where, t):
    """desc 會寫進 // 註解：換行會讓下一行變成程式碼，結尾的反斜線會把下一行（常常是 #define）吃進註解。"""
    d = t.get("desc", "")
    if not isinstance(d, str):
        raise SpecError(f"{where}：desc 要是字串")
    if "\n" in d or "\r" in d:
        raise SpecError(f"{where}：desc 不能有換行")
    if d.endswith("\\"):
        raise SpecError(f"{where}：desc 不能以反斜線結尾")


def validate(spec):
    block = spec.get("block")
    if not isinstance(block, dict):
        raise SpecError("缺少 [block]")
    check_name("區塊", block.get("name"), set())
    check_desc("[block]", block)
    need_int("[block]", "base", block.get("base"), 0, 0xFFFFFFFF)
    size = need_int("[block]", "size", block.get("size"), 4, 1 << 31)  # 標頭裡的 size 要放得進 32 位元
    if block["base"] % 4 or size % 4 or block["base"] + size > 1 << 32:
        raise SpecError("[block]：base、size 要 4 位元組對齊，而且不能超出 32 位元位址空間")
    regs = tables("檔案", "registers", spec.get("registers", []))
    if not regs:
        raise SpecError("沒有任何暫存器")
    names, offsets = set(), {}
    for r in regs:
        check_name("暫存器", r.get("name"), names)
        where = f"暫存器 {r['name']}"
        check_desc(where, r)
        off = need_int(where, "offset", r.get("offset"), 0, 0xFFFFFFFF)
        if off % 4:
            raise SpecError(f"{where}：位址 0x{off:x} 沒有 4 位元組對齊")
        if off + 4 > size:
            raise SpecError(f"{where}：位址 0x{off:x} 超出區塊（大小 0x{size:x}）")
        if off in offsets:
            raise SpecError(f"{where}：位址 0x{off:x} 和 {offsets[off]} 重複")
        offsets[off] = r["name"]
        fields = tables(where, "fields", r.get("fields", []))
        if not fields:
            raise SpecError(f"{where}：沒有欄位")
        fnames, used = set(), 0
        for f in fields:
            check_name(f"{where} 的欄位", f.get("name"), fnames)
            fw = f"{where} 的欄位 {f['name']}"
            check_desc(fw, f)
            lsb = need_int(fw, "lsb", f.get("lsb"), 0, 31)
            width = need_int(fw, "width", f.get("width"), 1, 32)
            if lsb + width > 32:
                raise SpecError(f"{fw}：位元 {lsb}–{lsb + width - 1} 超出 32 位元")
            mask = ((1 << width) - 1) << lsb
            if used & mask:
                raise SpecError(f"{fw}：和同一個暫存器的其他欄位重疊")
            used |= mask
            if f.get("access") not in ACCESS:
                raise SpecError(f"{fw}：讀寫屬性 {f.get('access')!r} 不認得（要是 {'、'.join(ACCESS)}）")
            reset = need_int(fw, "reset", f.get("reset", 0), 0, (1 << 32) - 1)
            if reset >= 1 << width:
                raise SpecError(f"{fw}：重置值 {reset} 放不進 {width} 位元")
            if f["access"] == "w1p" and reset != 0:
                raise SpecError(f"{fw}：w1p 讀回永遠是 0，重置值要是 0")
    enames = set()
    for e in tables("檔案", "enums", spec.get("enums", [])):
        check_name("列舉", e.get("name"), enames)
        check_desc(f"列舉 {e['name']}", e)
        vnames, values = set(), set()
        for v in tables(f"列舉 {e['name']}", "values", e.get("values", [])):
            check_name(f"列舉 {e['name']} 的值", v.get("name"), vnames)
            check_desc(f"列舉 {e['name']} 的 {v['name']}", v)
            val = need_int(f"列舉 {e['name']} 的 {v['name']}", "value", v.get("value"), 0, 0xFFFFFFFF)
            if val in values:
                raise SpecError(f"列舉 {e['name']} 的 {v['name']}：值 {val} 重複")
            values.add(val)
    # 名字在各自的範圍裡不重複，組成的巨集還是可能撞名（欄位叫 RW → <B>_<REG>_RW_MASK；
    # 暫存器 A_B 的欄位 C 和暫存器 A 的欄位 B_C）：照實際產生的 #define 檢查一次。
    seen = {}
    for line in generate(spec, "").splitlines():
        m = re.match(r"#define (\w+)", line)
        if m and m.group(1) in seen:
            raise SpecError(f"產生的巨集 {m.group(1)} 重複（兩個名字組成同一個巨集，改其中一個）")
        if m:
            seen[m.group(1)] = True
    return spec


def h32(v):
    return f"0x{v:08x}u"


def generate(spec, src_name):
    b = spec["block"]
    B = b["name"]
    out = [
        f"// {B} 的暫存器表。產生的檔案：不要手改，改 {src_name} 之後跑",
        f"//   python3 scripts/gen_regs.py {src_name} <這個檔案>",
        f"// {b.get('desc', '')}".rstrip(),
        "// C 與 C++ 共用（只有 #define）：模擬器與 RISC-V 韌體 include 同一份。",
        f"#ifndef BITEXACT_{B}_REGS_H",
        f"#define BITEXACT_{B}_REGS_H",
        "",
        f"#define {B}_BASE_ADDR {h32(b['base'])}",
        f"#define {B}_SIZE {h32(b['size'])}",
    ]
    regs = sorted(spec["registers"], key=lambda r: r["offset"])
    rows = []
    for r in regs:
        name = f"{B}_{r['name']}"
        masks = {a: 0 for a in ACCESS}
        reset = 0
        out += ["", f"// {r['name']}（0x{r['offset']:03x}）：{r.get('desc', '')}".rstrip()]
        out.append(f"#define {name}_OFFSET 0x{r['offset']:03x}u")
        for f in sorted(r["fields"], key=lambda f: f["lsb"]):
            mask = ((1 << f["width"]) - 1) << f["lsb"]
            masks[f["access"]] |= mask
            reset |= f.get("reset", 0) << f["lsb"]
            fname = f"{name}_{f['name']}"
            bits = f"{f['lsb']}" if f["width"] == 1 else f"{f['lsb'] + f['width'] - 1}:{f['lsb']}"
            out.append(f"//   [{bits}] {f['name']}（{f['access']}）：{f.get('desc', '')}".rstrip())
            out.append(f"#define {fname}_SHIFT {f['lsb']}u")
            out.append(f"#define {fname}_MASK {h32(mask)}")
            out.append(f"#define {fname}_WIDTH {f['width']}u")
        out.append(f"#define {name}_RESET {h32(reset)}")
        for a in ACCESS:
            out.append(f"#define {name}_{a.upper()}_MASK {h32(masks[a])}")
        rows.append(f"    X({r['name']}, 0x{r['offset']:03x}u, {h32(reset)}, {h32(masks['rw'])}, "
                    f"{h32(masks['w1c'])}, {h32(masks['w1p'])})")
    out += ["", "// 每個暫存器一次，照位址排：X(名字, 位址, 重置值, rw 遮罩, w1c 遮罩, w1p 遮罩)",
            f"#define {B}_REGISTER_LIST(X) \\"]
    out += [row + " \\" for row in rows[:-1]] + [rows[-1]]
    for e in spec.get("enums", []):
        out += ["", f"// {e['name']}：{e.get('desc', '')}".rstrip()]
        for v in e.get("values", []):
            out.append(f"#define {B}_{e['name']}_{v['name']} {v['value']}u  // {v.get('desc', '')}".rstrip())
    out += ["", f"#endif  // BITEXACT_{B}_REGS_H", ""]
    return "\n".join(out)


def main(argv):
    args = [a for a in argv if a != "--check"]
    check = "--check" in argv
    if len(args) != 2:
        print("用法：scripts/gen_regs.py <描述檔.toml> <輸出.h> [--check]", file=sys.stderr)
        return 2
    src, dst = Path(args[0]), Path(args[1])
    try:
        spec = validate(tomllib.loads(src.read_text(encoding="utf-8")))
    except OSError as e:
        print(f"gen_regs：讀不到 {src}：{e}", file=sys.stderr)
        return 2
    except tomllib.TOMLDecodeError as e:
        print(f"gen_regs：{src} 不是合法的 TOML：{e}", file=sys.stderr)
        return 1
    except SpecError as e:
        print(f"gen_regs：{src}：{e}", file=sys.stderr)
        return 1
    # 標頭裡寫相對於 repo 的路徑（不管從哪裡執行都一樣），找不到 repo 時寫檔名。
    try:
        name = src.resolve().relative_to(Path(__file__).resolve().parent.parent).as_posix()
    except ValueError:
        name = src.name
    text = generate(spec, name)
    if check:
        if dst.is_file() and dst.read_text(encoding="utf-8") == text:
            print(f"gen_regs：{dst} 和描述檔一致")
            return 0
        print(f"gen_regs：{dst} 和描述檔產生的不同（改了描述檔卻沒重新產生？）", file=sys.stderr)
        return 1
    dst.write_text(text, encoding="utf-8")
    print(f"gen_regs：寫到 {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
