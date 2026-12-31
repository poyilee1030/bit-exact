#!/usr/bin/env python3
"""syn/gate_sim.py — 把合成出來的網表包成和 rtl/npu_core.sv 同樣接腳的模組，讓原本的測試直接跑它。

用法：syn/gate_sim.py <網表 net.v> <工具目錄> <輸出目錄>        （由 scripts/check_netlist.sh 呼叫）

寫出：cells.v（元件庫裡每一種用到的元件在做什麼）、三塊緩衝區的行為（net.v 裡是黑盒子）、npu_core.sv（外殼）。
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import synth  # noqa: E402


def wrapper(source):
    """npu_core.sv 的接腳原樣搬過來，裡面換成網表。陣列的第 0 個元素在網表那一排線的最高位。"""
    head = source[source.index("module npu_core"):]
    head = head[:head.index("\n);") + 3]
    pins = []
    for name, array in re.findall(r"^\s*(?:input|output)\s+logic\s+(?:signed\s*)?(?:\[[^\]]*\]\s*)?(\w+)(\[\w+\])?", head, re.M):
        pins.append(f".{name}({{{', '.join(f'{name}[{i}]' for i in range(8))}}})" if array else f".{name}")
    return head + "\n  npu_core_net u_net (" + ", ".join(pins) + ");\nendmodule\n"


def main():
    if len(sys.argv) != 4:
        print("用法：syn/gate_sim.py <net.v> <工具目錄> <輸出目錄>", file=sys.stderr)
        return 2
    net_path, tools, out = (Path(a).resolve() for a in sys.argv[1:])
    out.mkdir(parents=True, exist_ok=True)
    net = net_path.read_text()
    lib = tools / "lib" / f"{synth.CELL}{synth.CORNERS['tt']}.lib"
    used = sorted(set(re.findall(rf"\b{synth.CELL}\w+", net)))
    (out / "cells.ys").write_text(f"read_liberty -ignore_miss_func {lib}\nselect -set used {' '.join(used)}\ndelete @used %n\nproc\n"
                                  f"write_verilog -noattr {out}/cells.v\n")
    (out / "buffers.ys").write_text("".join(
        f"read_slang -j 1 --top byte_buffer -G RD={rd} -G WR=8 {ROOT}/rtl/npu_pkg.sv {ROOT}/rtl/byte_buffer.sv\nproc; opt\n"
        f"rename byte_buffer byte_buffer$npu_core.{name}\nwrite_verilog -noattr {out}/{name}.v\ndesign -reset\n" for name, rd in synth.BUFFERS.items()))
    for script in ("cells.ys", "buffers.ys"):
        subprocess.run([str(tools / "bin/yosys"), "-q", str(out / script)], check=True)
    (out / "net.v").write_text(re.sub(r"^module npu_core\(", "module npu_core_net(", net, flags=re.M))
    (out / "npu_core.sv").write_text(wrapper((ROOT / "rtl/npu_core.sv").read_text()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
