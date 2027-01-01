#!/usr/bin/env python3
"""scripts/synth.py — 把 rtl/ 合成成真的邏輯閘，量面積和最高時脈（Step 55）。

用法：scripts/synth.py [--rtl 目錄] [--out 目錄] [--tools 目錄] [--json 檔案] [--timing-only]
      scripts/synth.py --memories [acc_ram] [buffer_rd8] [buffer_rd20] [--bytes N] [--jobs N]
                                                   # 重量記憶體，寫回 syn/memories.json（8 KiB 的緩衝區很久，見 baseline）

- 平常：合成運算邏輯（約 2 分鐘），記憶體的大小與延遲用 syn/memories.json 裡量好的；印面積表、
  每一段的最長路徑、兩個條件（tt、ss）下的最高時脈。--json 另外寫一份給程式讀的。
- --rtl 可以指到另一個版本的 rtl/，用來比較改之前和改之後。
- 工具與元件庫由 scripts/build_synth.sh 備好（預設在 ~/.local/synth）。

量到的是「合成後的估計」：沒有擺放、沒有拉線、時脈同時到每一個正反器。假設寫在 phase13.md。
結束碼：0 = 量完；1 = 工具失敗；2 = 用法錯誤或缺工具。
"""
import argparse
import json
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CORNERS = {"tt": "tt_025C_1v80", "ss": "ss_100C_1v60"}
CELL = "sky130_fd_sc_hd__"
MEMORIES = ROOT / "syn" / "memories.json"
PERIOD = 100.0  # 分析時的時脈週期（ns）。夠長就好：路徑多長跟它無關，最短週期 = PERIOD − 餘裕
LOAD_PF = 0.01  # 輸出接的負載：10 fF，約是三個閘的輸入
BUFFER_TARGET = 5000  # 緩衝區合成的目標（皮秒）
# 緩衝區有一百多萬個元件，ABC 平常的流程會先花很久找「功能相同的另一種接法」（&dch），對一大片選擇器沒有幫助。
# 只留對應到元件、加緩衝、調整大小這三步；和完整流程的差別見 baseline。
BUFFER_ABC = "+strash;&get,-n;&nf,{D};&put;buffer;upsize,{D};dnsize,{D};stime,-p"
# 三塊緩衝區：讀取埠數。寫入埠都是 8（npu_core.sv）。
BUFFERS = {"u_ibuf": 8, "u_wbuf": 20, "u_obuf": 8}
REAL_BYTES = 8192  # 一塊緩衝區多大（npu_pkg.sv 的 BUF_BYTES）；別的大小只用來試

# 每一段路徑：名字、report_checks 的條件（接腳的樣式）、先拿掉的接腳。
# 樣式都寫到最底層的元件（實例/元件/接腳）：跨好幾層都只是一條線的階層接腳，OpenSTA 的 -through 會漏掉。
GEMM = "u_compute/u_gemm"
# 除法器：Step 56 起是 avg_div（u_ppu/g_lane[…].u_div）；之前寫成 /，由下面的 submod 拆成 u_ppu/ppu_div。兩種都對得到，才比得了改之前和改之後。
STAGES = [
    ("平均池化的除法", {"through": ["u_ppu/*div*/*/*"]}, []),
    ("再量化", {"through": [GEMM + "/g_requant*/*/*"]}, []),
    ("池化：位址 → IBUF → 暫存器", {"from": "u_ppu/*/CLK", "through": ["u_ibuf/g_rd*/d*"], "to": "u_ppu/*/D"}, []),
    ("池化的位址 → IBUF → 乘加", {"from": "u_ppu/*/CLK", "through": ["u_ibuf/g_rd*/d*"], "to": f"{GEMM}/u_array/*/*/D {GEMM}/*/D"}, []),
    ("池化，不含除法", {"through": ["u_ppu/*/*"], "to": "u_obuf/wr/*"}, ["u_ppu/*div*/*/*"]),
    ("輸入：位址 → IBUF → 乘加", {"from": "u_compute/*/*/CLK", "through": ["u_ibuf/g_rd*/d*"], "to": f"{GEMM}/u_array/*/*/D {GEMM}/*/D"}, []),
    ("累加", {"to": GEMM + "/u_acc/g_col*mem/wr/*"}, []),
    ("權重：位址 → WBUF → 暫存器", {"through": ["u_wbuf/g_rd*/d*"]}, []),
    ("乘加陣列自己", {"from": GEMM + "/u_array/*/*/CLK", "to": GEMM + "/u_array/*/*/D"}, []),
    ("DMA 的窗口檢查", {"through": ["u_window/*/*"]}, []),
    ("輸出：DMA → OBUF → 匯流排", {"through": ["u_obuf/g_rd*/d*"]}, []),
]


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
    """運算邏輯：緩衝區與累加器是黑盒子，寫成 / 的除法另外成一個模組（不然它的面積和池化混在一起）。"""
    out = args.out / "logic"
    out.mkdir(parents=True, exist_ok=True)
    sources = [args.rtl / "npu_pkg.sv"] + sorted(p for p in args.rtl.glob("*.sv") if p.name != "npu_pkg.sv")
    return yosys(args.tools, out, f"""
read_slang -j 1 --top npu_core --keep-hierarchy {' '.join(map(str, sources))}
hierarchy -check -top npu_core
proc; opt; memory_collect; opt_clean
submod -name ppu_div ppu*/t:$div
read_slang -j 1 --top acc_ram {ROOT}/syn/acc_ram.sv
techmap -map {ROOT}/syn/acc_map.v acc_bank*
blackbox byte_buffer* acc_ram
synth -top npu_core -booth -noabc""" + mapping(lib, constr, out))


def synth_memory(args, lib, constr, name, top, source, target, script):
    out = args.out / name
    out.mkdir(parents=True, exist_ok=True)
    return yosys(args.tools, out, f"read_slang -j 1 --top {top} {source}\nhierarchy -check\nproc; opt; memory_collect; opt_clean\n"
                 f"rename -top memory\nsynth -top memory -noabc" + mapping(lib, constr, out, target, script))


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


def parse_path(text):
    """report_checks -format full 的一條路徑 → (要多久, [(這一步, 累計, 接腳)])。沒有路徑時回傳 None。

    「要多久」= 週期 − 餘裕：資料到的時間，加上終點的正反器要提早多少準備好（setup）。"""
    slack = re.search(r"^\s*(-?[\d.]+)\s+slack", text, re.M)
    if not slack:
        return None
    steps = [(float(m[1]), float(m[2]), m[3]) for m in re.finditer(r"^\s*(-?[\d.]+)\s+(-?[\d.]+) [\^v] (\S+) \(", text, re.M)]
    return round(PERIOD - float(slack[1]), 2), steps


def sections(text):
    """body 裡每一條路徑前面印一行 "@@ 名字"。"""
    parts = re.split(r"^@@ (.*)$", text, flags=re.M)
    return dict(zip(parts[1::2], parts[2::2]))


def report(name, *flags):
    return f'puts "@@ {name}"\nreport_checks -path_delay max -format full -digits 3 {" ".join(flags)}\n'


def found(patterns, body):
    """這些接腳都在才做：--rtl 指到舊版本時，有的模組還沒有（例如 Step 54 之前沒有窗口檢查）。表上會印「—」。"""
    return "if {" + " && ".join(f"[llength [get_pins -quiet {{{p}}}]]" for p in patterns) + "} {\n" + body + "}\n"


def time_memory(args, name):
    """讀：位址進來到資料出去。寫：位址（與寫入致能）、資料各要比時脈早多久到；位址要先解碼成「哪一格」，久得多。"""
    result = {}
    for corner in CORNERS:
        body = report("read_ns", "-from [get_ports rd_addr*]", "-to [all_outputs]")
        for key, ports in (("write_addr_ns", "wr_addr* we*"), ("write_data_ns", "wr_data*")):
            body += report(key, f"-from [get_ports {{{ports}}}]", "-to [all_registers -data_pins]")
        result[corner] = {k: parse_path(v)[0] for k, v in sections(sta(args, args.out / name, corner, "memory", body)).items()}
    return result


def measure_memories(args, lib, constr):
    """acc_ram 一種、緩衝區兩種（讀取埠 8 個與 20 個），同時跑；--memories 後面有名字時只跑那幾種。"""
    jobs = {"acc_ram": ("acc_ram", ROOT / "syn/acc_ram.sv", 1, None)}
    for rd in sorted(set(BUFFERS.values())):
        jobs[f"buffer_rd{rd}"] = ("byte_buffer", f"-G BYTES={args.bytes} -G RD={rd} -G WR=8 {args.rtl}/npu_pkg.sv {args.rtl}/byte_buffer.sv", BUFFER_TARGET, BUFFER_ABC)

    def one(name):
        where = name if name == "acc_ram" else f"{name}_{args.bytes}"  # 大小寫進目錄名：--timing-only 才不會拿到別的大小
        again = args.timing_only
        area = (last_area(args.out / where) if again else synth_memory(args, lib, constr, where, *jobs[name]))["design"]
        return name, {"area_um2": round(area["area"]), "flops_um2": round(area["sequential_area"]), "cells": area["num_cells"], **time_memory(args, where)}

    unknown = set(args.memories) - set(jobs)
    if unknown:
        fail(f"沒有這種記憶體：{'、'.join(sorted(unknown))}（有 {'、'.join(jobs)}）", 2)
    with ThreadPoolExecutor(args.jobs) as pool:
        return dict(pool.map(one, args.memories or jobs))


# ---- 記憶體的時序模型：一個讀取埠是一個「元件」，延遲用量到的 ----
def memory_model(memories, corner, out):
    """寫出 mem_<corner>.lib（讀取埠、寫入埠各一種元件）與 mem.v（用它們搭出緩衝區與 acc_ram）。"""
    cells, verilog = [], []

    def scalar(kind, value):
        return f'{kind} (scalar) {{ values("{value}"); }}'

    def read_cell(name, abits, dbits, delay):
        pins = "".join(f'pin (a{i}) {{ direction : input; capacitance : 0.0021; }}\n' for i in range(abits))
        related = " ".join(f"a{i}" for i in range(abits))
        arc = f'timing () {{ related_pin : "{related}"; timing_sense : non_unate; ' + " ".join(
            scalar(k, delay if k.startswith("cell") else 0.2) for k in ("cell_rise", "cell_fall", "rise_transition", "fall_transition")) + " }"
        pins += "".join(f'pin (d{i}) {{ direction : output; function : "a0"; {arc} }}\n' for i in range(dbits))
        cells.append(f"cell ({name}) {{ area : 0; dont_touch : true; {pins} }}")

    def write_cell(name, abits, dbits, m):
        """前 abits 個接腳是寫入致能與位址，後 dbits 個是資料。"""
        def arc(setup):
            return 'timing () { related_pin : "clk"; timing_type : setup_rising; ' + scalar("rise_constraint", setup) + scalar("fall_constraint", setup) + " }"
        pins = "pin (clk) { direction : input; clock : true; capacitance : 0.0021; }\n"
        pins += "".join(f"pin (i{i}) {{ direction : input; capacitance : 0.0021; {arc(m['write_addr_ns'] if i < abits else m['write_data_ns'])} }}\n"
                        for i in range(abits + dbits))
        cells.append(f"cell ({name}) {{ area : 0; dont_touch : true; {pins} }}")

    def wire(prefix, bits, signal, offset=0):
        return ", ".join(f".{prefix}{i}({signal}[{offset + i}])" for i in range(bits))

    abits = 13
    for rd in sorted(set(BUFFERS.values())):
        m = memories[f"buffer_rd{rd}"][corner]
        read_cell(f"buf_read{rd}", abits, 8, m["read_ns"])
        write_cell(f"buf_write{rd}", 8 + abits, 64, m)
    m = memories["acc_ram"][corner]
    read_cell("acc_read", 8, 33, m["read_ns"])
    write_cell("acc_write", 1 + 8, 33, m)
    for name, rd in BUFFERS.items():
        ports = "".join(f"  buf_read{rd} \\g_rd[{i}] ({wire('a', abits, 'rd_addr', i * abits)}, {wire('d', 8, 'rd_data', i * 8)});\n" for i in range(rd))
        verilog.append(f"module \\byte_buffer$npu_core.{name} (clk, we, wr_addr, wr_data, rd_addr, rd_data);\n  input clk; input [7:0] we; input [{abits - 1}:0] wr_addr; "
                       f"input [63:0] wr_data; input [{rd * abits - 1}:0] rd_addr; output [{rd * 8 - 1}:0] rd_data;\n{ports}"
                       f"  buf_write{rd} wr (.clk(clk), {wire('i', 8, 'we')}, "
                       + ", ".join(f".i{8 + i}(wr_addr[{i}])" for i in range(abits)) + ", " + ", ".join(f".i{8 + abits + i}(wr_data[{i}])" for i in range(64)) + ");\nendmodule\n")
    verilog.append("module acc_ram(clk, we, wr_addr, wr_data, rd_addr0, rd_data0, rd_addr1, rd_data1);\n  input clk; input we; input [7:0] wr_addr, rd_addr0, rd_addr1; "
                   "input [32:0] wr_data; output [32:0] rd_data0, rd_data1;\n" +
                   "".join(f"  acc_read r{p} ({wire('a', 8, f'rd_addr{p}')}, {wire('d', 33, f'rd_data{p}')});\n" for p in (0, 1)) +
                   "  acc_write wr (.clk(clk), .i0(we), " + ", ".join(f".i{1 + i}(wr_addr[{i}])" for i in range(8)) + ", " +
                   ", ".join(f".i{9 + i}(wr_data[{i}])" for i in range(33)) + ");\nendmodule\n")
    lib = out / f"mem_{corner}.lib"
    lib.write_text(f'library (mem_{corner}) {{\ndelay_model : table_lookup; time_unit : "1ns"; voltage_unit : "1V"; current_unit : "1mA"; '
                   'capacitive_load_unit (1, pf); pulling_resistance_unit : "1kohm"; leakage_power_unit : "1nW";\n'
                   "input_threshold_pct_rise : 50; input_threshold_pct_fall : 50; output_threshold_pct_rise : 50; output_threshold_pct_fall : 50;\n"
                   "slew_lower_threshold_pct_rise : 20; slew_lower_threshold_pct_fall : 20; slew_upper_threshold_pct_rise : 80; slew_upper_threshold_pct_fall : 80;\n"
                   + "\n".join(cells) + "\n}\n")
    (out / "mem.v").write_text("\n".join(verilog))
    return lib, out / "mem.v"


def time_logic(args, memories):
    out = args.out / "logic"
    body = report("全部")
    for name, ends, cut in STAGES:
        through = ends.get("through", [])
        flags = [f"-{side} [get_pins {{{ends[side]}}}]" for side in ("from", "to") if side in ends]
        body += "".join(found([p], f"set_false_path -through [get_pins {{{p}}}]\n") for p in cut)
        body += found([*through, *(ends[k] for k in ("from", "to") if k in ends)],
                      report(name, *(f"-through [get_pins {{{p}}}]" for p in through), *flags))
        body += "".join(found([p], f"unset_path_exceptions -through [get_pins {{{p}}}]\n") for p in cut)
    result = {}
    for corner in CORNERS:
        lib, model = memory_model(memories, corner, out)
        text = sta(args, out, corner, "npu_core", body, [lib], [model])
        result[corner] = {k: parse_path(v) for k, v in sections(text).items()}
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
    p.add_argument("--jobs", type=int, default=1, help="--memories 一次跑幾塊；8 KiB 的一塊要 5–8 GB 記憶體，16 GB 的電腦一次只能一塊")
    p.add_argument("--json", type=Path)
    p.add_argument("--timing-only", action="store_true", help="用 --out 裡上次合成的結果，只重做時序分析（--memories 也可以）")
    p.add_argument("--memories", nargs="*", metavar="名字", help="重量記憶體；後面可以接 acc_ram、buffer_rd8、buffer_rd20，沒接就全部")
    p.add_argument("--bytes", type=int, default=REAL_BYTES)
    args = p.parse_args(argv)
    args.rtl, args.out, args.tools = args.rtl.resolve(), args.out.resolve(), args.tools.resolve()
    for f in ("bin/yosys", "bin/sta", *(f"lib/{CELL}{c}.lib" for c in CORNERS.values())):
        if not (args.tools / f).is_file():
            fail(f"找不到 {args.tools / f}；先跑 scripts/build_synth.sh", 2)
    if not (args.rtl / "npu_core.sv").is_file():
        fail(f"{args.rtl} 裡沒有 npu_core.sv", 2)
    args.out.mkdir(parents=True, exist_ok=True)
    lib = args.tools / "lib" / f"{CELL}{CORNERS['tt']}.lib"
    constr = args.out / "abc.constr"
    constr.write_text(f"set_driving_cell {CELL}buf_1\nset_load {LOAD_PF * 1000:g} [all_outputs]\n")  # ABC 用 fF

    if args.memories is not None:
        result = measure_memories(args, lib, constr)
        # 只有這個 repo 自己的 RTL、真的大小，才寫回入庫的那一份。
        real = args.bytes == REAL_BYTES and args.rtl == ROOT / "rtl"
        target = MEMORIES if real else args.out / f"memories_{args.bytes}.json"
        old = json.loads(target.read_text()) if target.exists() else {}
        merged = {**(old if old.get("bytes") == args.bytes else {}), "bytes": args.bytes, **result}
        target.write_text(json.dumps(dict(sorted(merged.items())), indent=2) + "\n")
        for name, m in result.items():
            print(f"{name}: {m['area_um2'] / 1e6:.3f} mm²（正反器 {m['flops_um2'] / 1e6:.3f}）  讀 tt {m['tt']['read_ns']} ns、ss {m['ss']['read_ns']} ns")
        return 0

    memories = json.loads(MEMORIES.read_text()) if MEMORIES.is_file() else {}
    if memories.get("bytes") != REAL_BYTES or not {"acc_ram", *(f"buffer_rd{rd}" for rd in BUFFERS.values())} <= set(memories):
        fail(f"{MEMORIES} 沒有三種記憶體在真的大小（{REAL_BYTES} 位元組）下的數字；先跑 --memories", 2)
    stat = last_area(args.out / "logic") if args.timing_only else synth_logic(args, lib, constr)
    paths = time_logic(args, memories)
    table = areas(stat)
    logic = stat["design"]["area"]
    print(f"運算邏輯 {logic / 1e6:.3f} mm²（{stat['design']['num_cells']} 個元件）")
    print("模組             份數   只算自己 µm²     佔比   連同底下 µm²")
    for name, count, total, own, _ in table:
        print(f"{name:<16}{count:>5}{own:>15,.0f}{own / logic:>8.1%}{total:>15,.0f}")
    buffers = {b: memories[f"buffer_rd{rd}"]["area_um2"] for b, rd in BUFFERS.items()}
    acc = memories["acc_ram"]["area_um2"] * 8
    print("\n記憶體，照現在的寫法只能用正反器做：")
    for b, a in buffers.items():
        print(f"{b:<16}{a / 1e6:>8.2f} mm²")
    print(f"{'acc_ram × 8':<16}{acc / 1e6:>8.2f} mm²\n合計            {(sum(buffers.values()) + acc) / 1e6:>8.2f} mm²")
    net = (args.out / "logic/net.v").read_text()
    detail = {name: {"from": register_name(net, steps[0][2]), "to": steps[-1][2], "gates": len(steps) - 1, "segments": segments(steps)}
              for name, (_, steps) in ((k, v) for k, v in paths["tt"].items() if v)}
    print("\n最長路徑               tt（25 °C、1.8 V）       ss（100 °C、1.6 V）")
    for name in ["全部", *sorted((s[0] for s in STAGES), key=lambda n: -(paths["tt"].get(n) or [0])[0])]:
        cols = [f"{paths[c][name][0]:7.2f} ns {1000 / paths[c][name][0]:6.1f} MHz" if paths[c].get(name) else "      —           " for c in CORNERS]
        print(f"{name:<14}\t{'      '.join(cols)}")
    print("\n每一條怎麼走（tt；ns）")
    for name, d in detail.items():
        print(f"{name}：{d['from']} 出發，{d['gates']} 個元件，到 {d['to']}\n    " + " → ".join(f"{w or '頂層'} {t}" for w, t in d["segments"]))
    if paths["tt"]["全部"][0] > max(v[0] for k, v in paths["tt"].items() if v and k != "全部"):
        print("注意：最長的那一條不在上面任何一段裡，STAGES 少列了一種")
    if args.json:
        args.json.write_text(json.dumps({
            "logic_um2": round(logic), "logic_flops_um2": round(stat["design"]["sequential_area"]), "memories_um2": {**buffers, "acc_ram": acc}, "cells": stat["design"]["num_cells"],
            "modules": {r[0]: {"count": r[1], "total_um2": round(r[2]), "own_um2": round(r[3])} for r in table},
            "paths_ns": {c: {k: v[0] for k, v in got.items() if v} for c, got in paths.items()},
            "detail_tt": detail}, indent=2, ensure_ascii=False) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
