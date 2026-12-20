// format_stats：--stats 印的那一行。scripts/bench.sh 靠這個格式解析，所以格式本身要測。
#include <gtest/gtest.h>

#include "bitexact/stats.h"

using bitexact::format_stats;
using bitexact::RunStats;

namespace {

TEST(Stats, FormatsInstructionsSecondsAndMips) {
    EXPECT_EQ(format_stats(RunStats{48'000'000, 1.0}), "STATS    48000000 條指令、1.000 秒、48.00 MIPS");
    EXPECT_EQ(format_stats(RunStats{6'440'376, 0.15}), "STATS    6440376 條指令、0.150 秒、42.94 MIPS");
}

TEST(Stats, RoundsToTheShownDigits) {
    // 3 條 ÷ 0.0015 秒 = 2000 條／秒 = 0.002 MIPS：顯示到小數兩位是 0.00
    EXPECT_EQ(format_stats(RunStats{3, 0.0015}), "STATS    3 條指令、0.002 秒、0.00 MIPS");
}

TEST(Stats, ZeroTimeDoesNotDivide) {
    // 計時器的解析度不夠時量到 0 秒：不能除以 0，也不能印 inf
    EXPECT_EQ(format_stats(RunStats{1234, 0.0}), "STATS    1234 條指令、0.000 秒、MIPS 無法計算（時間太短）");
}

TEST(Stats, FormatsDecodeCacheHitRate) {
    EXPECT_EQ(bitexact::format_cache_stats(990, 10), "STATS    解碼快取命中 990 次、沒命中 10 次（命中率 99.00 %）");
    EXPECT_EQ(bitexact::format_cache_stats(0, 0), "STATS    解碼快取命中 0 次、沒命中 0 次（快取關著或沒有執行）");
}

}  // namespace
