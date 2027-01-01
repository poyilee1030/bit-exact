#!/usr/bin/env python3
"""tests/test_synth.py — scripts/synth.py 怎麼讀工具印出來的東西、怎麼算，與 syn/gate_sim.py 的外殼（Step 55）。

不需要 Yosys、OpenSTA 或元件庫：給它一小段它們會印的文字。真的合成一次要先花半小時建工具，不放進回歸。
結束碼：0 = 全過、1 = 有失敗。
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "syn"))
import gate_sim  # noqa: E402
import synth  # noqa: E402

PATH = """
@@ 除法
Startpoint: u_ppu/_7_ (rising edge-triggered flip-flop clocked by clk)

  Delay    Time   Description
-----------------------------------------------------------
   0.000    0.000   clock clk (rise edge)
   0.000    0.000 ^ u_ppu/_7_/CLK (sky130_fd_sc_hd__dfxtp_1)
   0.400    0.400 v u_ppu/_7_/Q (sky130_fd_sc_hd__dfxtp_1)
   0.300    0.700 ^ u_ppu/_8_/Y (sky130_fd_sc_hd__inv_1)
   2.000    2.700 ^ u_ppu/g_lane[0].u_div/_9_/X (sky130_fd_sc_hd__and2_0)
   0.100    2.800 v u_obuf/wr/i3 (buf_write8)
           2.800   data arrival time

  -0.200   99.800   library setup time
           99.800   data required time
-----------------------------------------------------------
           97.000   slack (MET)

@@ 沒有這種路徑
No paths found.
"""

NET = """module \\ppu$npu_core.u_ppu (clk, a);
  sky130_fd_sc_hd__dfxtp_1 _7_ (
    .CLK(clk),
    .D(_0_),
    .Q(\\fx [2])
  );
  sky130_fd_sc_hd__dfxtp_1 _70_ (
    .Q(other)
  );
endmodule
module npu_core(clk);
  sky130_fd_sc_hd__dfxtp_1 _7_ (
    .Q(stage[1])
  );
endmodule
"""


class Paths(unittest.TestCase):
    def setUp(self):
        self.got = {k: synth.parse_path(v) for k, v in synth.sections(PATH).items()}

    def test_longest_includes_the_setup_time(self):
        # 資料 2.8 ns 到，終點要早 0.2 ns 準備好：時脈最短 3.0 ns。
        self.assertEqual(self.got["除法"][0], 3.0)

    def test_no_path(self):
        self.assertIsNone(self.got["沒有這種路徑"])

    def test_slower_than_the_analysis_period(self):
        self.assertEqual(synth.parse_path("   -44.66   slack (VIOLATED)\n")[0], 144.66)

    def test_segments(self):
        self.assertEqual(synth.segments(self.got["除法"][1]), [("u_ppu", 0.7), ("u_ppu/g_lane[0].u_div", 2.0), ("u_obuf", 0.1)])

    def test_register_name(self):
        self.assertEqual(synth.register_name(NET, "u_ppu/_7_/CLK"), "u_ppu/fx[2]")
        self.assertEqual(synth.register_name(NET, "_7_/CLK"), "stage[1]")
        self.assertEqual(synth.register_name(NET, "u_ppu/_99_/CLK"), "u_ppu/_99_/CLK")
        self.assertEqual(synth.register_name(NET, "act_min[0]"), "act_min[0]")  # 從輸入接腳出發


class Areas(unittest.TestCase):
    STAT = {"modules": {
        "\\npu_core": {"area": 100.0, "sequential_area": 9.0, "num_cells_by_type": {"\\pe$npu_core.a": 1, "\\pe$npu_core.b": 1, "\\acc_ram": 8, "inv": 5}},
        "\\pe$npu_core.a": {"area": 30.0, "sequential_area": 4.0, "num_cells_by_type": {"inv": 3}},
        "\\pe$npu_core.b": {"area": 32.0, "sequential_area": 4.0, "num_cells_by_type": {"inv": 3}},
        "\\acc_ram": {"num_cells_by_type": {}}}}

    def test_same_module_added_up_and_children_taken_out(self):
        self.assertEqual(synth.areas(self.STAT), [["npu_core", 1, 100.0, 38.0, 9.0], ["pe", 2, 62.0, 62.0, 8.0]])

    def test_own_areas_add_up_to_the_whole(self):
        self.assertEqual(sum(r[3] for r in synth.areas(self.STAT)), 100.0)


class Memories(unittest.TestCase):
    M = {"acc_ram": {"tt": {"read_ns": 2.5, "write_addr_ns": 2.6, "write_data_ns": 0.4}}, "buffer_rd8": {"tt": {"read_ns": 5.0, "write_addr_ns": 3.0, "write_data_ns": 0.5}},
         "buffer_rd20": {"tt": {"read_ns": 6.0, "write_addr_ns": 3.5, "write_data_ns": 0.6}}}

    def test_every_port_has_its_own_timing(self):
        with tempfile.TemporaryDirectory() as d:
            lib, verilog = synth.memory_model(self.M, "tt", Path(d))
            lib, verilog = lib.read_text(), verilog.read_text()
        self.assertEqual(lib.count("cell ("), 6)
        self.assertEqual(lib.count("{"), lib.count("}"))
        self.assertIn('cell_rise (scalar) { values("6.0"); }', lib)
        # 緩衝區的寫入：8 個寫入致能與 13 個位址位元要早到（解碼），64 個資料位元不用那麼早。
        self.assertEqual(lib.count('rise_constraint (scalar) { values("3.0"); }'), 21)
        self.assertEqual(lib.count('rise_constraint (scalar) { values("0.5"); }'), 64)
        self.assertEqual(verilog.count("  buf_read8 "), 16)
        self.assertEqual(verilog.count("  buf_read20 "), 20)
        # 第 19 個埠：位址是第 19 組 13 位元，資料是第 19 個位元組。
        self.assertIn(".a12(rd_addr[259]), .d0(rd_data[152])", verilog)

    def test_recorded_memories_are_the_real_size(self):
        import json
        recorded = json.loads(synth.MEMORIES.read_text())
        self.assertEqual(recorded["bytes"], synth.REAL_BYTES)
        self.assertIn(f"BUF_BYTES = {synth.REAL_BYTES}", " ".join((ROOT / "rtl/npu_pkg.sv").read_text().split()))
        # 每一個位元至少要一個正反器（30.03 平方微米）：標錯大小的話這裡就不對。
        for rd in synth.BUFFERS.values():
            self.assertAlmostEqual(recorded[f"buffer_rd{rd}"]["flops_um2"], 8 * synth.REAL_BYTES * 30.0288, delta=1)
        for name in ("acc_ram", *(f"buffer_rd{rd}" for rd in synth.BUFFERS.values())):
            for corner in synth.CORNERS:
                self.assertGreater(recorded[name][corner]["read_ns"], 0)


class Wrapper(unittest.TestCase):
    def test_pins_of_the_real_top(self):
        text = gate_sim.wrapper((ROOT / "rtl/npu_core.sv").read_text())
        self.assertIn(".mem_strb({mem_strb[0], mem_strb[1], mem_strb[2], mem_strb[3], mem_strb[4], mem_strb[5], mem_strb[6], mem_strb[7]})", text)
        for pin in (".clk", ".refused", ".in_zp", ".stage"):
            self.assertRegex(text, rf"\{pin}[,)]")


class Usage(unittest.TestCase):
    def test_missing_tools(self):
        r = subprocess.run([sys.executable, ROOT / "scripts/synth.py", "--tools", "/nowhere"], capture_output=True, text=True, check=False)
        self.assertEqual(r.returncode, 2)
        self.assertIn("build_synth.sh", r.stderr)


if __name__ == "__main__":
    unittest.main()
