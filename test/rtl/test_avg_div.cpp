// rtl/avg_div.sv：標準答案是 C++ 的整數除法，照 docs/quant-spec.md 8.1 的寫法（.5 遠離 0）。
#include <gtest/gtest.h>

#include <Vavg_div.h>

#include <cstdint>
#include <random>

#include "dut.h"

namespace {
using bitexact::rtl_test::from_bits;
using bitexact::rtl_test::to_bits;

constexpr int kSteps = 8;  // 規格第 5 節：除法 8 個週期

int model(int sum, int count) { return sum > 0 ? (sum + count / 2) / count : (sum - count / 2) / count; }

class AvgDiv {
  public:
    AvgDiv() : dut_("avg_div") {}
    // 第 0 到第 7 個週期；答案在最後一個週期看，不必再等一個上升緣。
    int divide(int sum, int count) {
        dut_->sum = to_bits<22>(sum);
        dut_->count = static_cast<uint16_t>(count);
        for (int i = 0; i < kSteps; ++i) {
            dut_->step = static_cast<uint8_t>(i);
            if (i + 1 < kSteps) dut_.tick();
        }
        dut_.settle();
        const int q = from_bits<9>(dut_->quotient);
        dut_.tick();
        return q;
    }

  private:
    bitexact::rtl_test::ClockedDut<Vavg_div> dut_;
};

// 個數 1–40：每一個可能的總和都試，商、餘數、進位與正負號的每一種組合都有。
TEST(AvgDiv, EverySumForSmallCounts) {
    AvgDiv d;
    for (int count = 1; count <= 40; ++count)
        for (int sum = -128 * count; sum <= 127 * count; ++sum)
            ASSERT_EQ(d.divide(sum, count), model(sum, count)) << sum << " ÷ " << count;
}

// 大的個數：兩端、剛好 .5 的兩側，再加上隨機。上一題留在暫存器裡的東西不能影響下一題。
TEST(AvgDiv, LargeCounts) {
    AvgDiv d;
    std::mt19937_64 rng(56);
    for (int i = 0; i < 20000; ++i) {
        const int count = i % 4 == 0 ? 8192 - i % 7 : 1 + static_cast<int>(rng() % 8192);
        const int q = static_cast<int>(rng() % 255) - 127, half = q * count + count / 2;
        for (const int sum : {-128 * count, 127 * count, half, half - 1, half + 1, -half,
                              static_cast<int>(rng() % static_cast<uint64_t>(255 * count + 1)) - 128 * count}) {
            if (sum < -128 * count || sum > 127 * count) continue;
            ASSERT_EQ(d.divide(sum, count), model(sum, count)) << sum << " ÷ " << count;
        }
    }
}
}  // namespace
