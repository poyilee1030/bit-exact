#!/usr/bin/env python3
"""tests/test_locate_failure.py — scripts/locate_failure.py 每一種定位，用假的 log 與張量檢查（Step 19）。

真的突變（改壞模型、看 regress.sh 指對地方）在 tests/test_regress_locate.sh；這裡只檢查從 log 撿資訊、
分類「錯在再量化還是乘加」、找兩份傾印第一個不同的地方這些純函式，跑得很快。
結束碼：0 = 全過、1 = 有失敗。
"""
import subprocess
import sys
import unittest
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import locate_failure as lf  # noqa: E402


class FromLogs(unittest.TestCase):
    def test_build_points_at_the_first_compiler_error(self):
        log = "[1/9] Building\n/src/a.cpp:12:5: error: expected ';'\n/src/b.cpp:3:1: error: second\n"
        self.assertEqual(lf.locate_build(log), ["定位：/src/a.cpp:12:5：expected ';'"])

    def test_unit_lists_failed_tests_and_the_first_failing_check(self):
        log = ("/x/test/test_hart.cpp:42: Failure\nExpected equality\n[  FAILED  ] Hart.Add (0 ms)\n"
               "[  FAILED  ] 2 tests, listed below:\n[  FAILED  ] Hart.Add\n[  FAILED  ] Csr.Write\n")
        lines = lf.locate_unit(log)
        self.assertEqual(lines[0], "定位：2 個單元測試沒過，第一個是 Hart.Add")
        self.assertIn("test_hart.cpp:42", lines[1])

    def test_qemu_unit_names_the_test_and_what_was_wrong(self):
        log = ("...F.\n======\nERROR: test_a (__main__.X.test_a)\nTraceback (most recent call last):\n  File \"t.py\", line 3\n"
               "RuntimeError: no reply\n\n======\n"
               "FAIL: test_wrong_width_is_ignored (__main__.ToHost.test_wrong_width_is_ignored)\nTraceback\n"
               "AssertionError: 用 1 個位元組寫 0x1 到 0x80001000：不該結束\n\n---\nRan 9 tests\nFAILED (failures=1, errors=1)\n")
        self.assertIs(lf.HANDLERS["qemu-unit"], lf.locate_unittest)
        self.assertIn(lf.locate_unittest, lf.LOG_ONLY)
        self.assertEqual(lf.locate_unittest(log), ["定位：2 個測試沒過，第一個是 test_a：RuntimeError: no reply",
                                                   "  全部：test_a、test_wrong_width_is_ignored"])
        self.assertIsNone(lf.locate_unittest("nothing here"))

    def test_qemu_build_points_at_the_compiler_error(self):
        self.assertIs(lf.HANDLERS["qemu-build"], lf.locate_build)
        linux = lf.HANDLERS["linux-build"]
        self.assertEqual(linux("這些設定被核心的設定工具拿掉了，多半是…：\n  CONFIG_A=y\n  CONFIG_B=y\n"), ["定位：核心的設定被拿掉了：CONFIG_A=y、CONFIG_B=y"])
        self.assertIn("main.c:7:1", linux("init/main.c:7:1: error: x\n")[0])

    def test_spike_diff_gives_the_instruction_number_and_pc(self):
        log = ("SAME     a.elf：120 條\nDIFF     rv32ui-p-sltu\n    不同：第 57 條（上一條 pc=0x80000188）\n"
               "      pc=0x8000018c（0x00b6b733）\n      x14：本模型 0x00000000，Spike 0x00000001\n")
        lines = lf.locate_spike_diff(log)
        self.assertEqual(lines[0], "定位：rv32ui-p-sltu 和 Spike 逐指令比：第 57 條 pc=0x8000018c（指令 0x00b6b733）")
        self.assertIn("x14：本模型 0x00000000，Spike 0x00000001", lines[2])

    def test_random_program_is_named_by_its_seed(self):
        log = ("DIFF     種子 17（第 17 支程式）\n    不同：第 57 條（上一條 pc=0x80000188）\n"
               "      pc=0x8000018c（0x00b6b733）\n      x14：本模型 0x00000000，Spike 0x00000001\n程式留在 build/random-fail/seed17.S\n")
        self.assertIs(lf.HANDLERS["random-isa"], lf.locate_spike_diff)
        lines = lf.locate_spike_diff(log)
        self.assertEqual(lines[0], "定位：種子 17 和 Spike 逐指令比：第 57 條 pc=0x8000018c（指令 0x00b6b733）")
        self.assertIn("x14：本模型 0x00000000，Spike 0x00000001", lines[2])

    def test_rtl_unit_puts_the_cycle_and_the_row_first(self):
        log = ("/x/test/rtl/test_skew_delay.cpp:62: Failure\nExpected equality of these values:\n  out[r]\n"
               "    Which is: 23\n  want\n    Which is: 13\n週期 2、第 2 列：應該晚 2 個週期，實際只晚 1 個（早了 1 個）\n\n"
               "[  FAILED  ] SkewDelay.RowRIsRCyclesLate (0 ms)\n[  FAILED  ] SkewDelay.RowRIsRCyclesLate\n")
        lines = lf.locate_rtl_unit(log)
        self.assertEqual(lines[0], "定位：SkewDelay.RowRIsRCyclesLate：週期 2、第 2 列：應該晚 2 個週期，實際只晚 1 個（早了 1 個）")
        self.assertIn("test_skew_delay.cpp:62", lines[1])

    def test_rtl_unit_takes_the_name_from_the_same_failure_as_the_cycle(self):
        log = ("/x/test_requant.cpp:9: Failure\n[  FAILED  ] Requant.Vectors (0 ms)\n"
               "/x/test_skew_delay.cpp:62: Failure\n週期 2、第 2 列：應該晚 2 個週期，實際只晚 1 個（早了 1 個）\n\n"
               "[  FAILED  ] SkewDelay.RandomStream (0 ms)\n"
               "[  FAILED  ] Requant.Vectors\n[  FAILED  ] SkewDelay.RandomStream\n")
        self.assertTrue(lf.locate_rtl_unit(log)[0].startswith("定位：SkewDelay.RandomStream：週期 2、"))

    def test_rtl_unit_points_at_the_smallest_broken_module(self):
        """延遲線壞了，把它包在裡面的矩陣乘法也跟著紅，而且排在前面（照字母）：要指延遲線。"""
        log = ("/x/test_gemm.cpp:69: Failure\n週期 12、輸出 (p, m) = (0, 1)：RTL 的累加值 71，模型 36\n"
               "[  FAILED  ] GemmRtl.ExampleB (0 ms)\n[  FAILED  ] GemmRtl.ExampleB\n"
               "/x/test_skew_delay.cpp:62: Failure\n週期 2、第 2 列：應該晚 2 個週期，實際只晚 1 個（早了 1 個）\n\n"
               "[  FAILED  ] SkewDelay.RowRIsRCyclesLate (0 ms)\n[  FAILED  ] SkewDelay.RowRIsRCyclesLate\n")
        lines = lf.locate_rtl_unit(log)
        self.assertTrue(lines[0].startswith("定位：SkewDelay.RowRIsRCyclesLate：週期 2、第 2 列"), lines[0])
        self.assertIn("test_skew_delay.cpp:62", lines[1])

    def test_rtl_unit_points_at_the_smallest_even_without_a_cycle(self):
        """夾值的測試不印週期；它壞了，包著它的都紅，還是要指它。"""
        log = ("/x/test_gemm.cpp:69: Failure\n週期 12、輸出 (p, m) = (0, 1)：RTL 的累加值 71，模型 36\n[  FAILED  ] GemmRtl.B (0 ms)\n"
               "/x/test_sat_clamp.cpp:30: Failure\n[  FAILED  ] SatClamp.AroundTheBounds (0 ms)\n"
               "[  FAILED  ] GemmRtl.B\n[  FAILED  ] SatClamp.AroundTheBounds\n")
        lines = lf.locate_rtl_unit(log)
        self.assertEqual(lines[0], "定位：2 個單元測試沒過，最小的模組是 SatClamp.AroundTheBounds")
        self.assertIn("test_sat_clamp.cpp:30", lines[1])

    def test_rtl_unit_takes_the_first_difference_line(self):
        log = ("/x/test_requant.cpp:80: Failure\nFailed\n第一個不同：再量化錯在「RDBPOT」，acc=-68\n  RDBPOT： RTL 1，模型 0\n"
               "[  FAILED  ] Requant.RandomMillion (9 ms)\n[  FAILED  ] Requant.RandomMillion\n")
        self.assertEqual(lf.locate_rtl_unit(log)[0], "定位：Requant.RandomMillion：第一個不同：再量化錯在「RDBPOT」，acc=-68")

    def test_rtl_unit_shows_the_first_assertion_of_the_same_test(self):
        """斷言在違規的那個週期就叫，比最後的比對早：附在第二行。前面通過的測試（故意違規的 Sva）印的不算。"""
        log = ("[ RUN      ] Sva.DmaRules\n[25] %Error: dma_sva.sv:24: Assertion failed in TOP.dma_sva.hold_until_ack: 故意的\n[       OK ] Sva.DmaRules (0 ms)\n"
               "[ RUN      ] NpuRandom.ThreeModelsAgree\n[38905] %Error: gemm_ctrl_sva.sv:36: Assertion failed in TOP.npu_core.u_compute.u_gemm.u_ctrl.u_sva.drain_cycles: 排空應該剛好 2N − 2 個週期\n"
               "[38905] %Error: gemm_ctrl_sva.sv:40: Assertion failed in TOP.x: 第二條\n/x/test_npu_random.cpp:143: Failure\n第一個不同：種子 1：累加值\n[  FAILED  ] NpuRandom.ThreeModelsAgree (3 ms)\n")
        lines = lf.locate_rtl_unit(log)
        self.assertEqual(lines[0], "定位：NpuRandom.ThreeModelsAgree：第一個不同：種子 1：累加值")
        self.assertEqual(lines[1], "  更早叫的斷言：週期 3890，gemm_ctrl_sva.sv:36 drain_cycles：排空應該剛好 2N − 2 個週期")

    def test_rtl_unit_stopped_by_an_assertion(self):
        """模擬器裡的 RTL（RtlEngine）遇到斷言會直接停掉整個程式：沒有 FAILED 那一行，也要說得出是哪個測試、哪一條。"""
        log = ("[ RUN      ] NpuDevice.A\n[       OK ] NpuDevice.A (0 ms)\n[ RUN      ] NpuDevice.SoftReset\n"
               "[12285] %Error: dma_sva.sv:33: Assertion failed in TOP.npu_core.u_dma.u_sva.ack_needs_req: 沒有人要求\n"
               "%Error: /r/rtl/sva/dma_sva.sv:33: Verilog $stop\nAborting...\n")
        self.assertEqual(lf.locate_rtl_unit(log), ["定位：NpuDevice.SoftReset：斷言在週期 1228 叫了：dma_sva.sv:33 ack_needs_req：沒有人要求"])

    def test_rtl_unit_without_a_cycle_falls_back_to_the_test_name(self):
        log = "/x/test_sat_clamp.cpp:9: Failure\n[  FAILED  ] SatClamp.AroundTheBounds\n"
        self.assertEqual(lf.locate_rtl_unit(log)[0], "定位：1 個單元測試沒過，第一個是 SatClamp.AroundTheBounds")

    def test_rtl_lint_gives_the_warning_the_file_and_the_line(self):
        log = ("PASS  sat_clamp\n%Warning-BLKSEQ: /r/rtl/skew_delay.sv:31:16: Blocking assignment '=' in sequential logic process\n"
               "FAIL  skew_delay\n")
        self.assertEqual(lf.locate_rtl_lint(log)[0],
                         "定位：skew_delay.sv:31：BLKSEQ：Blocking assignment '=' in sequential logic process")

    def test_rtl_items_are_located_without_a_simulator(self):
        import tempfile
        with tempfile.NamedTemporaryFile("w", suffix=".log") as f:
            f.write("%Error: /r/rtl/a.sv:3:1: syntax error, unexpected endmodule\n")
            f.flush()
            r = subprocess.run([sys.executable, str(ROOT / "scripts" / "locate_failure.py"), "rtl-lint", "--log", f.name],
                               capture_output=True, text=True)
        self.assertEqual(r.returncode, 0)
        self.assertIn("定位：a.sv:3：syntax error", r.stdout)

    def test_nothing_to_locate_says_so(self):
        r = subprocess.run([sys.executable, str(ROOT / "scripts" / "locate_failure.py"), "book"],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 1)
        self.assertIn("沒有更細的位置", r.stdout)


class Tensors(unittest.TestCase):
    def test_same_accumulator_means_requantize(self):
        acc = np.array([[[[5, 7]]]])
        self.assertIn("錯在再量化", lf.classify(acc, acc.copy(), (0, 0, 0, 1), "conv2d"))

    def test_different_accumulator_means_mac(self):
        a, b = np.array([[[[5, 7]]]]), np.array([[[[5, 8]]]])
        self.assertIn("錯在乘加", lf.classify(a, b, (0, 0, 0, 1), "conv2d"))

    def test_no_accumulator_means_the_layer_itself(self):
        self.assertIn("沒有累加器", lf.classify(None, None, (0, 0, 0, 0), "relu"))

    def test_first_between_finds_image_layer_and_coordinate(self):
        same = (np.zeros((1, 2, 2, 1), np.int8), None)
        a = [[same, same], [same, (np.zeros((1, 1, 1, 3), np.int8), np.zeros((1, 1, 1, 3), np.int32))]]
        b = [[same, same], [same, (np.zeros((1, 1, 1, 3), np.int8), np.array([[[[0, 0, 9]]]], np.int32))]]
        self.assertEqual(lf.first_between(a, b)[:3], (1, 1, (0, 0, 0, 2)))
        self.assertIsNone(lf.first_between(a, a))


class WithAFakeSimulator(unittest.TestCase):
    """用一支假的 bitexact（shell 腳本）重現「只有某一種模式出錯」的情況。"""

    def fake(self, body):
        import os
        import tempfile
        d = tempfile.mkdtemp()
        path = Path(d) / "bitexact"
        path.write_text("#!/usr/bin/env bash\n" + body)
        os.chmod(path, 0o755)
        (Path(d) / "npu_demo_poll.elf").write_text("")
        (Path(d) / "npu_demo_irq.elf").write_text("")
        return str(path), d

    def test_firmware_error_only_with_the_cycle_model_is_found(self):
        bx, d = self.fake(
            'case "$*" in\n'
            '  *--npu-model=cycle*) echo "npu error 6 (OVERFLOW) at image 3 layer 2"; exit 1 ;;\n'
            '  *) echo "layer 0 8x8x8 crc 0x00000000"; exit 0 ;;\n'
            'esac\n')
        lines = lf.locate_fw(bitexact=bx, root=str(ROOT), fw_dir=d)
        self.assertIsNotNone(lines)
        self.assertIn("錯誤碼 6（OVERFLOW）：第 3 張第 2 層", lines[0])
        self.assertIn("NPU 架構模型", lines[0])

    def test_rtl_firmware_items_only_run_the_rtl(self):
        bx, d = self.fake(
            'case "$*" in\n'
            '  *--npu-model=rtl*) echo "npu error 7 (TOO_LARGE) at image 0 layer 4"; exit 1 ;;\n'
            '  *) echo "npu error 6 (OVERFLOW) at image 9 layer 9"; exit 1 ;;\n'
            'esac\n')
        lines = lf.locate_rtl_fw(bitexact=bx, root=str(ROOT), fw_dir=d)
        self.assertIn("錯誤碼 7（TOO_LARGE）：第 0 張第 4 層", lines[0])
        self.assertIn("RTL", lines[0])

    def test_rtl_that_cannot_finish_is_a_location(self):
        # 傾印給的是壞檔：功能模型先跑成功才會輪到 RTL，所以假的 bitexact 只有 rtl 失敗。
        real = ROOT / "models" / "tiny_cnn.bin"
        self.assertTrue(real.exists())
        bx, _ = self.fake(
            'case "$*" in\n'
            '  *--npu-model=rtl*) echo "npu-run：影像 0：RtlEngine 沒有做完" >&2; exit 2 ;;\n'
            '  *) printf "BXDP\\001\\000\\000\\000\\000\\000\\000\\000\\007\\000\\000\\000" > "$5"; exit 0 ;;\n'
            'esac\n')
        lines = lf.locate_rtl_e2e(bitexact=bx, root=str(ROOT))
        self.assertIn("定位：RTL（預設緩衝區）跑不完", lines[0])

    def test_explain_failure_shows_the_reason(self):
        bx, _ = self.fake('echo "npu-run：沒有第 9 層" >&2; exit 2\n')
        lines = lf.explain(bx, "m", "i", (0, 9, (0, 0, 0, 0)))
        self.assertTrue(any("沒有第 9 層" in l for l in lines), lines)

    def test_shapes_that_differ_are_a_location_not_a_crash(self):
        a = [[(np.zeros((1, 7, 8, 8), np.int8), None)]]
        b = [[(np.zeros((1, 8, 8, 8), np.int8), None)]]
        hit = lf.first_between(a, b)
        self.assertEqual(hit[:3], (0, 0, None))


class QemuBoard(unittest.TestCase):
    def test_first_failure_and_its_detail(self):
        log = ("PASS  官方測試 67 支\n    | crc32-O0：結束碼 模擬器 0、QEMU 1；no tohost\n    | 3c3\n"
               "FAIL  C 程式的輸出不同\nFAIL  FreeRTOS\ntest_qemu_board：1 過、2 沒過\n")
        self.assertIs(lf.HANDLERS["qemu-board"], lf.locate_scenarios)
        self.assertIs(lf.HANDLERS["qemu-fw"], lf.locate_scenarios)
        for name in ("linux-boot", "linux-probe", "linux-selftest", "linux-uapi", "linux-cnn", "linux-stress"):
            self.assertIs(lf.HANDLERS[name], lf.locate_scenarios)
        bad = "random_layers：種子 17（conv2d，8×8×1 → 8×8×8，388 週期）：NumPy 溢位，C++ 沒有"
        self.assertEqual(lf.HANDLERS["qemu-npu-random"](bad + "\n"), ["定位：" + bad])
        self.assertIn("test_x", lf.HANDLERS["qemu-npu-random"]("1000 層\nFAIL: test_x (a.B.test_x)\nAssertionError: 1 != 2\n")[0])
        self.assertEqual(lf.locate_scenarios(log), ["定位：2 個情境沒過，第一個是「C 程式的輸出不同」",
                                                    "  crc32-O0：結束碼 模擬器 0、QEMU 1；no tohost"])

    def test_details_after_the_failure(self):
        log = "PASS  a\nFAIL  b\n    | diff 1\n    | diff 2\nPASS  c\n"
        self.assertEqual(lf.locate_scenarios(log), ["定位：1 個情境沒過，第一個是「b」", "  diff 1"])


class PythonUnittest(unittest.TestCase):
    """例外的名字前面會有模組名（qemu_qtest.QemuGone）；一段不能吃到下一段去。"""
    LOG = """======================================================================
ERROR: test_reset (__main__.ToHost.test_reset)
----------------------------------------------------------------------
Traceback (most recent call last):
  File "tests/qemu_qtest.py", line 66, in command
    raise QemuGone(line)
qemu_qtest.QemuGone: system_reset

======================================================================
FAIL: test_one (__main__.ToHost.test_one)
----------------------------------------------------------------------
Traceback (most recent call last):
AssertionError: 1 != 0

----------------------------------------------------------------------
Ran 9 tests in 0.2s

FAILED (failures=1, errors=1)
"""

    def test_exception_with_a_module_name(self):
        lines = lf.locate_unittest(self.LOG)
        self.assertEqual(lines[0], "定位：2 個測試沒過，第一個是 test_reset：qemu_qtest.QemuGone: system_reset")
        self.assertEqual(lines[1], "  全部：test_reset、test_one")


if __name__ == "__main__":
    unittest.main()
