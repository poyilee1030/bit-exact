// rtl/sat_clamp.sv：標準答案是 C++ 的 std::clamp（64 位元，不會溢位）。
#include <gtest/gtest.h>

#include <Vsat_clamp.h>

#include <algorithm>
#include <cstdint>
#include <random>

#include "dut.h"

namespace {
using bitexact::rtl_test::from_bits;
using bitexact::rtl_test::to_bits;

constexpr int64_t kMax33 = (int64_t{1} << 32) - 1;  // 33 位元有號數的範圍
constexpr int64_t kMin33 = -(int64_t{1} << 32);

class SatClamp : public ::testing::Test {
  protected:
    // 組合邏輯：給輸入、eval() 一次、讀輸出，沒有時脈。
    int32_t clamp(int64_t value, int32_t lo, int32_t hi) {
        dut_.value = static_cast<uint64_t>(value) & ((uint64_t{1} << 33) - 1);
        dut_.lo = static_cast<uint8_t>(to_bits<8>(lo));
        dut_.hi = static_cast<uint8_t>(to_bits<8>(hi));
        dut_.eval();
        return from_bits<8>(dut_.result);
    }
    void expect_like_cpp(int64_t value, int32_t lo, int32_t hi) {
        ASSERT_EQ(clamp(value, lo, hi), std::clamp<int64_t>(value, lo, hi))
            << "value=" << value << " lo=" << lo << " hi=" << hi;
    }
    Vsat_clamp dut_;
};

// 界線的上下各一個值、33 位元的兩端：夾值最容易錯的地方。
TEST_F(SatClamp, AroundTheBounds) {
    for (const auto& [lo, hi] : {std::pair{-128, 127}, {-1, 127}, {-128, -128}, {0, 0}, {127, 127}, {-5, 6}})
        for (const int64_t v : {int64_t{lo} - 1, int64_t{lo}, int64_t{lo} + 1, int64_t{hi} - 1, int64_t{hi},
                                int64_t{hi} + 1, int64_t{0}, int64_t{-1}, kMin33, kMin33 + 1, kMax33 - 1, kMax33})
            expect_like_cpp(v, lo, hi);
}

// 低 8 位元看起來在範圍內、其實很大的數：只看低位元的寫法會在這裡錯。
TEST_F(SatClamp, HighBitsMatter) {
    EXPECT_EQ(clamp(256 + 5, -128, 127), 127);
    EXPECT_EQ(clamp(-256 + 5, -128, 127), -128);
    EXPECT_EQ(clamp((int64_t{1} << 32) - 200, -128, 127), 127);
}

TEST_F(SatClamp, RandomLikeStdClamp) {
    std::mt19937_64 rng(20);  // 固定種子：每次跑同一批
    for (int i = 0; i < 100000; ++i) {
        int32_t lo = static_cast<int32_t>(rng() % 256) - 128, hi = static_cast<int32_t>(rng() % 256) - 128;
        if (lo > hi) std::swap(lo, hi);
        // 位移量隨機：大數、小數都要常出現。
        const int64_t v = (static_cast<int64_t>(rng()) >> 31) >> (rng() % 32);
        expect_like_cpp(v, lo, hi);
        if (HasFatalFailure()) return;  // 第一組不同就停：ASSERT 只會離開 expect_like_cpp，不會離開這個迴圈
    }
}
}  // namespace
