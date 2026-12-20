# docs/examples/step06/fail_at_3.S — 第六章用：用 riscv-tests 的巨集寫一個「第 3 項會失敗」的測試，
# 看 bitexact run 怎麼回報。TEST_CASE(編號, 暫存器, 期待值, 指令…)：執行指令，暫存器不等於期待值就失敗。
#include "riscv_test.h"
#include "test_macros.h"

RVTEST_RV32U
RVTEST_CODE_BEGIN

  TEST_CASE(2, x1, 5, li x1, 5)       # 第 2 項：對
  TEST_CASE(3, x1, 6, li x1, 7)       # 第 3 項：故意寫錯（期待 6，實際 7）

  TEST_PASSFAIL

RVTEST_CODE_END

  .data
RVTEST_DATA_BEGIN
  TEST_DATA
RVTEST_DATA_END
