#!/usr/bin/env python3
"""scripts/synth.py — 把 rtl/ 合成成真的邏輯閘，量面積和最高時脈（Step 55；記憶體換成 SRAM 是 Step 58）。

用法：scripts/synth.py [--rtl 目錄] [--out 目錄] [--tools 目錄] [--json 檔案] [--timing-only] [--access tt,ss]

- 合成運算邏輯（約 1 分鐘）；緩衝區與累加器是現成的 SRAM（rtl/sram_1rw1r.sv 的每一份換成一塊），面積是那一塊版圖的大小。
  印面積表、每一種路徑的最長一條、兩個條件（tt、ss）下的最高時脈。--json 另外寫一份給程式讀的。
- --access：SRAM 在時脈的下降緣之後幾 ns 出值（tt 與 ss）。這是假設，不是量到的，見下面的 ACCESS。
- --rtl 可以指到另一個版本的 rtl/，用來比較改之前和改之後；要是用 SRAM 的版本（Step 58 起）。
- 工具與元件庫由 scripts/build_synth.sh 備好（預設在 ~/.local/synth）。

量到的是「合成後的估計」：沒有擺放、沒有拉線、時脈同時到每一個正反器。假設寫在 phase13.md。
結束碼：0 = 量完；1 = 工具失敗；2 = 用法錯誤或缺工具。
"""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CORNERS = {"tt": "tt_025C_1v80", "ss": "ss_100C_1v60"}
CELL = "sky130_fd_sc_hd__"
PERIOD = 100.0  # 分析時的時脈週期（ns）。夠長就好：路徑多長跟它無關，最短週期 = PERIOD − 餘裕
LOAD_PF = 0.01  # 輸出接的負載：10 fF，約是三個閘的輸入
# rtl/sram_1rw1r.sv 的兩種大小（列數）各換成哪一塊現成的 SRAM；寬都是 32 位元，埠都是一個讀寫、一個只讀。
SRAMS = {512: "sky130_sram_2kbyte_1rw1r_32x512_8", 256: "sky130_sram_1kbyte_1rw1r_32x256_8"}
SRAM_LIB = "{}_TT_1p8V_25C.lib"
# 下降緣之後幾 ns 出值。隨附的 .lib 寫 0.4–0.5 ns，但那是公式估的（產生它的紀錄寫著 Analytical model enabled），不採用；
# 同一包的 Verilog 模型用 3 ns。這裡 tt 用 3 ns；ss 沒有資料，照標準元件慢的倍數（約 2.1 倍）放大。
ACCESS = {"tt": 3.0, "ss": 6.3}
SS_SLOWER = {"tt": 1.0, "ss": 2.1}  # 位址、資料要提早多久準備好（.lib 的 setup）也照這個倍數

# 每一段路徑：名字、report_checks 的條件（接腳的樣式）、先拿掉的接腳。
# 樣式都寫到最底層的元件（實例/元件/接腳）：跨好幾層都只是一條線的階層接腳，OpenSTA 的 -through 會漏掉。
GEMM = "u_compute/u_gemm"
IBUF, WBUF, OBUF, ACC = (f"{u}/*/ram" for u in ("u_ibuf", "u_wbuf", "u_obuf", GEMM + "/u_acc"))
INPUTS = "{0}/csb* {0}/web* {0}/wmask* {0}/addr* {0}/din*"
STAGES = [
    ("平均池化的除法", {"through": ["u_ppu/*div*/*/*"]}, []),
    ("再量化", {"through": [GEMM + "/g_requant*/*/*"]}, []),
    ("池化：比較 → OBUF", {"from": "u_ppu/*/CLK", "to": INPUTS.format(OBUF)}, ["u_ppu/*div*/*/*"]),
    ("IBUF → 池化 → OBUF", {"from": "*/CLK", "through": ["u_ppu/*/*"], "to": INPUTS.format(OBUF)}, ["u_ppu/*div*/*/*"]),
    ("算 IBUF 的位址", {"to": INPUTS.format(IBUF)}, []),
    ("算 WBUF 的位址", {"to": INPUTS.format(WBUF)}, []),
    ("累加", {"to": INPUTS.format(ACC)}, []),
    ("乘加陣列", {"to": GEMM + "/u_array/*/*/D"}, []),
    ("DMA 的窗口檢查", {"through": ["u_window/*/*"]}, []),
    ("IBUF 出值 → 正反器", {"sram": IBUF}, []),
    ("WBUF 出值 → 正反器", {"sram": WBUF}, []),
    ("OBUF 出值 → 正反器", {"sram": OBUF}, []),
    ("累加器出值 → 正反器", {"sram": ACC}, []),
]

REST = "SRAM 以外的全部"  # 有一整個週期可以用的每一條路，不管有沒有列在 STAGES 裡


def fail(message, code=1):
    print(message, file=sys.stderr)
    sys.exit(code)


def run(cmd, log):
    with open(log, "w") as f:
        code = subprocess.run([str(c) for c in cmd], stdout=f, stderr=subprocess.STDOUT, cwd=ROOT, check=False).returncode
    if code != 0:
        fail(f"{Path(cmd[0]).name} 失敗（{log}）：\n" + "\n".join(Path(log).read_text().splitlines()[-15:]))


# ---- 合成 ----
def mapping(lib, constr, out, target=1, script=None):
    """邏輯 → 元件庫裡的閘。target 是希望多少皮秒走完；1 是做不到的目標：叫 ABC 盡量快，不是真的要跑這麼快。"""
    return f"""
dfflibmap -liberty {lib}
abc -liberty {lib} -constr {constr} -D {target}{f' -script {script}' if script else ''} -dont_use *probe* -dont_use *lpflow*
hilomap -singleton -hicell {CELL}conb_1 HI -locell {CELL}conb_1 LO
opt_clean -purge
tee -o {out}/area.json stat -liberty {lib} -json
write_verilog -noattr -noexpr -nohex {out}/net.v
"""


def last_area(out):
    """--timing-only：上次合成的面積報表。"""
    if not (out / "area.json").is_file():
        fail(f"{out} 裡沒有上次合成的結果；先不要加 --timing-only", 2)
    return json.loads((out / "area.json").read_text())


def yosys(tools, out, script):
    (out / "run.ys").write_text(script)
    run([tools / "bin/yosys", "-q", "-l", out / "yosys.log", out / "run.ys"], out / "yosys.out")
    return json.loads((out / "area.json").read_text())


def synth_logic(args, lib, constr):
    """運算邏輯。SRAM 是黑盒子。"""
    out = args.out / "logic"
    out.mkdir(parents=True, exist_ok=True)
    sources = [args.rtl / "npu_pkg.sv"] + sorted(p for p in args.rtl.glob("*.sv") if p.name != "npu_pkg.sv")
    return yosys(args.tools, out, f"""
read_slang -j 1 --top npu_core --keep-hierarchy {' '.join(map(str, sources))}
hierarchy -check -top npu_core
proc; opt; memory_collect; opt_clean
blackbox sram_1rw1r*
synth -top npu_core -booth -noabc""" + mapping(lib, constr, out))


# ---- 時序 ----
TCL_HEAD = """
{libs}
read_verilog {net}
{extra}
link_design {top}
create_clock -name clk -period {period} [get_ports clk]
set_input_delay 0 -clock clk [all_inputs -no_clocks]
set_output_delay 0 -clock clk [all_outputs]
set_load {load} [all_outputs]
"""


def sta(args, out, corner, top, body, libs=(), extra=()):
    tcl = out / f"sta_{corner}.tcl"
    all_libs = [args.tools / "lib" / f"{CELL}{CORNERS[corner]}.lib", *libs]
    tcl.write_text(TCL_HEAD.format(libs="\n".join(f"read_liberty {p}" for p in all_libs), net=out / "net.v", top=top, period=PERIOD,
                                   extra="\n".join(f"read_verilog {p}" for p in extra), load=LOAD_PF) + body)
    run([args.tools / "bin/sta", "-no_splash", "-exit", tcl], out / f"sta_{corner}.txt")
    text = (out / f"sta_{corner}.txt").read_text()
    if "Error" in text:
        fail(f"OpenSTA 有錯（{out}/sta_{corner}.txt）：" + next(line for line in text.splitlines() if "Error" in line))
    return text


def parse_path(text, half=False):
    """report_checks -format full 的一條路徑 → (時脈最短幾 ns, [(這一步, 累計, 接腳)])。沒有路徑時回傳 None。

    週期 − 餘裕 = 資料到的時間，加上終點的正反器要提早多少準備好（setup）。
    half：從 SRAM 出來的路在下降緣才出發，只有半個週期可以用，所以週期至少要這一段的兩倍。"""
    slack = re.search(r"^\s*(-?[\d.]+)\s+slack", text, re.M)
    if not slack:
        return None
    steps = [(float(m[1]), float(m[2]), m[3]) for m in re.finditer(r"^\s*(-?[\d.]+)\s+(-?[\d.]+) [\^v] (\S+) \(", text, re.M)]
    need = PERIOD - float(slack[1])
    return round(2 * (need - PERIOD / 2) if half else need, 2), steps


def sections(text):
    """body 裡每一條路徑前面印一行 "@@ 名字"。"""
    parts = re.split(r"^@@ (.*)$", text, flags=re.M)
    return dict(zip(parts[1::2], parts[2::2]))


def report(name, *flags):
    return f'puts "@@ {name}"\nreport_checks -path_delay max -format full -digits 3 {" ".join(flags)}\n'


def found(patterns, body):
    """這些接腳都在才做：改過的 RTL（--rtl）可能少了某個模組，表上會印「—」。"""
    return "if {" + " && ".join(f"[llength [get_pins -quiet {{{p}}}]]" for p in patterns) + "} {\n" + body + "}\n"


# ---- SRAM：網表裡的黑盒子換成現成的那一塊 ----
def sram_boxes(net):
    """網表用到的每一個 SRAM 模組 → 它有幾列。名字像 sram_1rw1r$npu_core.u_ibuf.g_copy[0].g_bank[0].u_sram。"""
    boxes = {}
    for name in re.findall(r"^\s*\\?(sram_1rw1r\$\S+)\s+\S", net, re.M):
        boxes[name] = 256 if ".u_acc." in name else 512
    if not boxes:
        fail("網表裡沒有 SRAM：這是 Step 58 之前合成的。重跑 scripts/synth.py，不要加 --timing-only", 2)
    return boxes


def macro(rows):
    pins = [".clk0(clk)", ".clk1(clk)", *(f".{p}({p})" for p in ("csb0", "web0", "wmask0", "addr0", "din0", "dout0", "csb1", "addr1", "dout1"))]
    return f"  {SRAMS[rows]} ram ({', '.join(pins)});"


def sram_wrappers(boxes, inside=None):
    """每一個 SRAM 模組的內容：裡面就是一塊現成的 SRAM，實例名 ram。兩個埠用同一個時脈。inside 可以換成別的內容（syn/gate_sim.py）。"""
    text = []
    for name, rows in sorted(boxes.items()):
        a = rows.bit_length() - 2
        text.append(f"module \\{name} (clk, csb0, web0, wmask0, addr0, din0, dout0, csb1, addr1, dout1);\n  input clk, csb0, web0, csb1; input [3:0] wmask0; "
                    f"input [{a}:0] addr0, addr1; input [31:0] din0; output [31:0] dout0, dout1;\n"
                    f"{inside(rows) if inside else macro(rows)}\nendmodule\n")
    return "\n".join(text)


def sram_area(lib_text):
    return float(re.search(r"^\s*area\s*:\s*([\d.]+)", lib_text, re.M)[1])


def sram_lib(text, corner, access):
    """現成的 .lib 改三件事，其他照舊：出值的延遲換成假設的 access、轉換時間 0.2 ns、setup 依條件放大。"""
    def table(kind, value):
        nonlocal text
        pattern = rf"({kind}\s*\([A-Z_]+\)\s*\{{\s*values\()([^)]*)(\))"
        text, n = re.subn(pattern, lambda m: m[1] + re.sub(r"-?\d+\.\d+", f"{value:g}", m[2]) + m[3], text)
        assert n > 0, kind

    for edge in ("rise", "fall"):
        table(f"cell_{edge}", access)
        table(f"{edge}_transition", 0.2)
    def scale(m):
        return re.sub(r"\d+\.\d+(?=[,\"])", lambda v: f"{float(v[0]) * SS_SLOWER[corner]:g}", m[0])
    return re.sub(r"timing_type\s*:\s*setup_rising.*?\}\s*fall_constraint.*?\}", scale, text, flags=re.S)


def time_logic(args):
    out = args.out / "logic"
    (out / "sram.v").write_text(sram_wrappers(sram_boxes((out / "net.v").read_text())))
    outputs = [f"{ram}/dout*" for ram in (IBUF, WBUF, OBUF, ACC)]
    cut = "".join(found([p], f"set_false_path -through [get_pins {{{p}}}]\n") for p in outputs)
    uncut = "".join(found([p], f"unset_path_exceptions -through [get_pins {{{p}}}]\n") for p in outputs)
    # SRAM 在下降緣之後才出值，只剩半個週期；別的路徑有一整個週期。先把 SRAM 出來的路拿掉，量其他的。
    body = cut + report(REST)
    for name, ends, more in STAGES:
        if "sram" in ends:
            continue
        through = ends.get("through", [])
        flags = [f"-{side} [get_pins {{{ends[side]}}}]" for side in ("from", "to") if side in ends]
        body += "".join(found([p], f"set_false_path -through [get_pins {{{p}}}]\n") for p in more)
        body += found([*through, *(ends[k] for k in ("from", "to") if k in ends)],
                      report(name, *(f"-through [get_pins {{{p}}}]" for p in through), *flags))
        body += "".join(found([p], f"unset_path_exceptions -through [get_pins {{{p}}}]\n") for p in more)
    body += uncut + "".join(report(name, f"-through [get_pins {{{ends['sram']}/dout*}}]") for name, ends, _ in STAGES if "sram" in ends)
    half = {name for name, ends, _ in STAGES if "sram" in ends}
    result = {}
    for corner in CORNERS:
        libs = []
        for name in SRAMS.values():
            libs.append(out / f"{name}_{corner}.lib")
            libs[-1].write_text(sram_lib((args.tools / "lib" / SRAM_LIB.format(name)).read_text(), corner, args.access[corner]))
        got = {k: parse_path(v, k in half) for k, v in sections(sta(args, out, corner, "npu_core", body, libs, [out / "sram.v"])).items()}
        if not all(got.get(k) for k in half):
            fail(f"{out}/net.v 裡找不到從 SRAM 出來的路：實例的名字和 STAGES 對不上")
        got["全部"] = max((v for v in got.values() if v), key=lambda v: v[0])
        result[corner] = got
    return result


# ---- 整理 ----
def segments(steps):
    """一條路徑 → [(在哪個實例裡, 花了幾 ns)]，照走的順序；同一個實例連著的幾個閘合成一段。"""
    parts = []
    for delay, _, pin in steps:
        where = "/".join(pin.split("/")[:-2])  # 去掉元件和接腳
        if parts and parts[-1][0] == where:
            parts[-1][1] += delay
        else:
            parts.append([where, delay])
    return [(w, round(d, 2)) for w, d in parts if d > 0]


def register_name(net, pin):
    """路徑的起點是 _10813_ 這種流水號；到網表裡找它的輸出接到哪一條線，換回 RTL 裡的名字。找不到就照原樣。"""
    if "/" not in pin:  # 從輸入接腳出發
        return pin
    *path, cell, _ = pin.split("/")
    inside = "npu_core" if not path else r"\S+\$npu_core\." + re.escape(".".join(path))
    module = re.search(rf"^module \\?{inside}\s*\(.*?^endmodule", net, re.M | re.S)
    q = module and re.search(rf"\b{re.escape(cell)} \((?:(?!\n  \);).)*?\.Q\(([^)]*)\)", module[0], re.S)
    return "/".join([*path, q[1].strip().lstrip("\\").replace(" ", "")]) if q else pin


def kind(module):
    """slang 把每一份實例展開成自己的模組：requant$npu_core.….g_requant[3].u_requant → requant。"""
    return module.lstrip("\\").split("$")[0]


def areas(stat):
    """[模組, 幾份, 自己加底下的面積, 只有自己的面積, 正反器的面積]，大的在前。單位是平方微米。"""
    modules = {name.lstrip("\\"): m for name, m in stat["modules"].items()}
    table = {}
    for name, m in modules.items():
        children = sum(modules[c.lstrip("\\")].get("area", 0) * n for c, n in m.get("num_cells_by_type", {}).items() if c.lstrip("\\") in modules)
        row = table.setdefault(kind(name), [0, 0.0, 0.0, 0.0])
        row[0] += 1
        row[1] += m.get("area", 0)
        row[2] += m.get("area", 0) - children
        row[3] += m.get("sequential_area", 0)
    return sorted(([k, *v] for k, v in table.items() if v[1] > 0), key=lambda r: -r[2])


def main(argv=None):
    p = argparse.ArgumentParser(description="合成 rtl/，量面積和最高時脈", add_help=True)
    p.add_argument("--rtl", type=Path, default=ROOT / "rtl")
    p.add_argument("--out", type=Path, default=ROOT / "build/synth55")
    p.add_argument("--tools", type=Path, default=Path.home() / ".local/synth")
    p.add_argument("--json", type=Path)
    p.add_argument("--timing-only", action="store_true", help="用 --out 裡上次合成的結果，只重做時序分析")
    p.add_argument("--access", type=lambda t: dict(zip(CORNERS, map(float, t.split(",")), strict=True)), default=ACCESS,
                   metavar="tt,ss", help="SRAM 在下降緣之後幾 ns 出值（預設 %(default)s）")
    args = p.parse_args(argv)
    args.rtl, args.out, args.tools = args.rtl.resolve(), args.out.resolve(), args.tools.resolve()
    needed = ("bin/yosys", "bin/sta", *(f"lib/{CELL}{c}.lib" for c in CORNERS.values()), *(f"lib/{SRAM_LIB.format(n)}" for n in SRAMS.values()))
    for f in needed:
        if not (args.tools / f).is_file():
            fail(f"找不到 {args.tools / f}；先跑 scripts/build_synth.sh", 2)
    if not (args.rtl / "sram_1rw1r.sv").is_file():
        fail(f"{args.rtl} 裡沒有 sram_1rw1r.sv（Step 58 之前的版本要用當時的 scripts/synth.py）", 2)
    args.out.mkdir(parents=True, exist_ok=True)
    lib = args.tools / "lib" / f"{CELL}{CORNERS['tt']}.lib"
    constr = args.out / "abc.constr"
    constr.write_text(f"set_driving_cell {CELL}buf_1\nset_load {LOAD_PF * 1000:g} [all_outputs]\n")  # ABC 用 fF

    stat = last_area(args.out / "logic") if args.timing_only else synth_logic(args, lib, constr)
    paths = time_logic(args)
    table = areas(stat)
    logic = stat["design"]["area"]
    print(f"運算邏輯 {logic / 1e6:.3f} mm²（{stat['design']['num_cells']} 個元件）")
    print("模組             份數   只算自己 µm²     佔比   連同底下 µm²")
    for name, count, total, own, _ in table:
        print(f"{name:<16}{count:>5}{own:>15,.0f}{own / logic:>8.1%}{total:>15,.0f}")
    net = (args.out / "logic/net.v").read_text()
    size = {rows: sram_area((args.tools / "lib" / SRAM_LIB.format(name)).read_text()) for rows, name in SRAMS.items()}
    memories = {}
    for name, rows in sram_boxes(net).items():
        where = next(u for u in ("u_ibuf", "u_wbuf", "u_obuf", "u_acc") if f".{u}." in name)
        count, kib, area = memories.get(where, (0, 0, 0))
        memories[where] = (count + 1, kib + rows * 4 / 1024, area + size[rows])
    print("\nSRAM（面積是現成版圖的大小）：")
    for name, (count, kib, area) in sorted(memories.items()):
        print(f"{name:<8}{count:>3} 塊、{kib:>4.0f} KiB {area / 1e6:>8.3f} mm²")
    memory = sum(a for _, _, a in memories.values())
    print(f"合計 {memory / 1e6:.3f} mm²")
    detail = {name: {"from": register_name(net, steps[0][2]), "to": steps[-1][2], "gates": len(steps) - 1, "segments": segments(steps)}
              for name, (_, steps) in ((k, v) for k, v in paths["tt"].items() if v)}
    print("\n時脈最短               tt（25 °C、1.8 V）       ss（100 °C、1.6 V）")
    for name in ["全部", *sorted((s[0] for s in STAGES), key=lambda n: -(paths["tt"].get(n) or [0])[0])]:
        cols = [f"{paths[c][name][0]:7.2f} ns {1000 / paths[c][name][0]:6.1f} MHz" if paths[c].get(name) else "      —           " for c in CORNERS]
        print(f"{name:<14}\t{'      '.join(cols)}")
    # SRAM 的延遲是假設的，所以說清楚它可以錯多少：慢到幾 ns 之前，時脈都由別的路決定。
    half = [s[0] for s in STAGES if "sram" in s[1]]
    allowed = {}
    for c in CORNERS:
        allowed[c] = round(args.access[c] + (paths[c][REST][0] - max(paths[c][k][0] for k in half)) / 2, 2)
        print(f"SRAM 在下降緣之後 {allowed[c]:.2f} ns 以內出值，{c} 的時脈就由別的路決定（這次假設 {args.access[c]:g} ns）")
    if paths["tt"][REST][0] > max(v[0] for k, v in paths["tt"].items() if v and k not in ("全部", REST, *half)):
        print("注意：最長的那一條不在上面任何一段裡，STAGES 少列了一種")
    print("\n每一條怎麼走（tt；ns）")
    for name, d in detail.items():
        print(f"{name}：{d['from']} 出發，{d['gates']} 個元件，到 {d['to']}\n    " + " → ".join(f"{w or '頂層'} {t}" for w, t in d["segments"]))
    if args.json:
        args.json.write_text(json.dumps({
            "logic_um2": round(logic), "logic_flops_um2": round(stat["design"]["sequential_area"]), "cells": stat["design"]["num_cells"],
            "srams": {k: {"count": n, "kib": kib, "area_um2": round(a)} for k, (n, kib, a) in sorted(memories.items())},
            "access_ns": args.access, "access_allowed_ns": allowed,
            "modules": {r[0]: {"count": r[1], "total_um2": round(r[2]), "own_um2": round(r[3])} for r in table},
            "paths_ns": {c: {k: v[0] for k, v in got.items() if v} for c, got in paths.items()},
            "detail_tt": detail}, indent=2, ensure_ascii=False) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
