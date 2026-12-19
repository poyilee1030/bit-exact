// 煙霧測試：確認建置、GoogleTest、ctest、sanitizer 串得起來。
#include <gtest/gtest.h>

#include "bitexact/version.h"

// TEST(測試組, 測試名) 定義一個測試；gtest_discover_tests 讓它在 ctest 裡顯示成 Smoke.VersionMatchesProject。
// EXPECT_EQ 不相等時印出兩邊的值並把這個測試記為失敗（ASSERT_EQ 則會立刻結束這個測試）。
TEST(Smoke, VersionMatchesProject) {
    EXPECT_EQ(bitexact::version(), "0.1.0");
}
