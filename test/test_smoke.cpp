// 煙霧測試：確認建置、GoogleTest、ctest、sanitizer 串得起來。
#include <gtest/gtest.h>

#include "bitexact/version.h"

TEST(Smoke, VersionMatchesProject) {
    EXPECT_EQ(bitexact::version(), "0.1.0");
}
