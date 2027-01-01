#!/usr/bin/env python3
"""tests/test_synth.py — scripts/synth.py 怎麼讀工具印出來的東西、怎麼算，與 syn/gate_sim.py 的外殼（Step 55）。

不需要 Yosys、OpenSTA 或元件庫：給它一小段它們會印的文字。真的合成一次要先花半小時建工具，不放進回歸。
結束碼：0 = 全過、1 = 有失敗。
"""
import contextlib
import io
import subprocess
import sys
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
   0.100    2.800 v u_obuf/g_bank[0].u_sram/ram/din0[3] (ram)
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
        self.assertEqual(synth.segments(self.got["除法"][1]), [("u_ppu", 0.7), ("u_ppu/g_lane[0].u_div", 2.0), ("u_obuf/g_bank[0].u_sram", 0.1)])

    def test_register_name(self):
        self.assertEqual(synth.register_name(NET, "u_ppu/_7_/CLK"), "u_ppu/fx[2]")
        self.assertEqual(synth.register_name(NET, "_7_/CLK"), "stage[1]")
        self.assertEqual(synth.register_name(NET, "u_ppu/_99_/CLK"), "u_ppu/_99_/CLK")
        self.assertEqual(synth.register_name(NET, "act_min[0]"), "act_min[0]")  # 從輸入接腳出發


class Areas(unittest.TestCase):
    STAT = {"modules": {
        "\\npu_core": {"area": 100.0, "sequential_area": 9.0, "num_cells_by_type": {"\\pe$npu_core.a": 1, "\\pe$npu_core.b": 1, "\\sram": 8, "inv": 5}},
        "\\pe$npu_core.a": {"area": 30.0, "sequential_area": 4.0, "num_cells_by_type": {"inv": 3}},
        "\\pe$npu_core.b": {"area": 32.0, "sequential_area": 4.0, "num_cells_by_type": {"inv": 3}},
        "\\sram": {"num_cells_by_type": {}}}}

    def test_same_module_added_up_and_children_taken_out(self):
        self.assertEqual(synth.areas(self.STAT), [["npu_core", 1, 100.0, 38.0, 9.0], ["pe", 2, 62.0, 62.0, 8.0]])

    def test_own_areas_add_up_to_the_whole(self):
        self.assertEqual(sum(r[3] for r in synth.areas(self.STAT)), 100.0)


SRAM_LIB = """
library (x) {
cell (ram){
    area : 284538.474;
        timing(){
            timing_type : setup_rising;
            related_pin  : "clk0";
            rise_constraint(CONSTRAINT_TABLE) {
            values("0.100, 0.100",\
                   "0.100, 0.100");
            }
            fall_constraint(CONSTRAINT_TABLE) {
            values("0.200, 0.200");
            }
        }
        timing(){
            timing_type : hold_rising;
            rise_constraint(CONSTRAINT_TABLE) {
            values("-0.056, -0.056");
            }
            fall_constraint(CONSTRAINT_TABLE) {
            values("-0.056, -0.056");
            }
        }
            timing_type : falling_edge;
            cell_rise(CELL_TABLE) {
            values("0.383, 0.412",\
                   "0.383, 0.412");
            }
            cell_fall(CELL_TABLE) {
            values("0.383, 0.412");
            }
            rise_transition(CELL_TABLE) {
            values("0.002, 0.005");
            }
            fall_transition(CELL_TABLE) {
            values("0.002, 0.005");
            }
}}
"""


class Srams(unittest.TestCase):
    def test_half_a_cycle(self):
        # 在下降緣（50 ns）出發，過 4.5 ns 到、終點要早 0.5 ns：這 5 ns 只佔半個週期，所以週期至少 10 ns。
        self.assertEqual(synth.parse_path("   45.000   slack (MET)\n", half=True)[0], 10.0)

    def test_only_the_assumed_numbers_change(self):
        got = synth.sram_lib(SRAM_LIB, "ss", 6.5)
        self.assertEqual(got.count("6.5"), 6)
        self.assertNotIn("0.383", got)
        self.assertIn('values("0.21, 0.21"', got)   # setup 照慢的倍數
        self.assertIn('values("0.42, 0.42")', got)
        self.assertEqual(got.count("-0.056"), 4)    # hold 不動
        self.assertEqual(got.count("{"), SRAM_LIB.count("{"))
        self.assertEqual(synth.sram_area(got), 284538.474)

    def test_every_black_box_becomes_a_macro(self):
        net = """module npu_core(clk);
  \\sram_1rw1r$npu_core.u_ibuf.g_copy[3].g_bank[1].u_sram  \\g_copy[3].g_bank[1].u_sram  (
    .clk(clk)
  );
  \\sram_1rw1r$npu_core.u_compute.u_gemm.u_acc.g_col[0].u_sram  \\g_col[0].u_sram  (
    .clk(clk)
  );
endmodule
"""
        boxes = synth.sram_boxes(net)
        self.assertEqual(sorted(boxes.values()), [256, 512])
        text = synth.sram_wrappers(boxes)
        self.assertEqual(text.count("endmodule"), 2)
        self.assertRegex(text, r"g_bank\[1\]\.u_sram \(clk.*\n.*input \[8:0\] addr0, addr1;.*\n  sky130_sram_2kbyte_1rw1r_32x512_8 ram \(\.clk0\(clk\), \.clk1\(clk\)")
        self.assertRegex(text, r"g_col\[0\]\.u_sram \(clk.*\n.*input \[7:0\] addr0, addr1;.*\n  sky130_sram_1kbyte_1rw1r_32x256_8 ram ")

    def test_a_netlist_from_before_the_srams_is_refused(self):
        with self.assertRaises(SystemExit) as e, contextlib.redirect_stderr(io.StringIO()) as err:
            synth.sram_boxes("module npu_core(clk);\nendmodule\n")
        self.assertEqual(e.exception.code, 2)
        self.assertIn("--timing-only", err.getvalue())

    def test_sizes_match_the_rtl(self):
        package = " ".join((ROOT / "rtl/npu_pkg.sv").read_text().split())
        self.assertIn("SRAM_ROWS = 512;", package)  # 緩衝區的一塊
        self.assertIn("ACC_ROWS = 256;", package)   # 累加器的一塊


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
