// 再量化（Step 11）。每一個期待值都從規格（docs/quant-spec.md）手算，再用 TFLite／gemmlowp 的原始碼核對過。
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

#include "bitexact/npu/quant.h"

namespace npu = bitexact::npu;
using npu::multiply_by_quantized_multiplier;
using npu::quantize_multiplier;
using npu::requantize;
using npu::rounding_divide_by_pot;
using npu::saturating_rounding_doubling_high_mul;

namespace {

constexpr int32_t kMin = std::numeric_limits<int32_t>::min();
constexpr int32_t kMax = std::numeric_limits<int32_t>::max();
constexpr int32_t kHalf = 1 << 30;  // Q31 的 0.5

TEST(Srdhm, RoundsHalfTowardPlusInfinity) {
    // a × b ÷ 2^31：b = 2^30 時就是 a ÷ 2
    EXPECT_EQ(saturating_rounding_doubling_high_mul(3, kHalf), 2);    // 1.5 → 2
    EXPECT_EQ(saturating_rounding_doubling_high_mul(-3, kHalf), -1);  // -1.5 → -1（往 +∞，不是遠離 0）
    EXPECT_EQ(saturating_rounding_doubling_high_mul(5, kHalf), 3);    // 2.5 → 3
    EXPECT_EQ(saturating_rounding_doubling_high_mul(-5, kHalf), -2);  // -2.5 → -2
    EXPECT_EQ(saturating_rounding_doubling_high_mul(1, kHalf), 1);    // 0.5 → 1
    EXPECT_EQ(saturating_rounding_doubling_high_mul(-1, kHalf), 0);   // -0.5 → 0
    EXPECT_EQ(saturating_rounding_doubling_high_mul(0, kMax), 0);
}

TEST(Srdhm, OnlyMinTimesMinSaturates) {
    EXPECT_EQ(saturating_rounding_doubling_high_mul(kMin, kMin), kMax);  // (-1) × (-1) = 1 放不進 Q31
    EXPECT_EQ(saturating_rounding_doubling_high_mul(kMin, kMax), -2147483647);
    EXPECT_EQ(saturating_rounding_doubling_high_mul(kMax, kMax), 2147483646);
}

TEST(Rdbpot, RoundsHalfAwayFromZero) {
    EXPECT_EQ(rounding_divide_by_pot(5, 1), 3);    // 2.5 → 3
    EXPECT_EQ(rounding_divide_by_pot(-5, 1), -3);  // -2.5 → -3（遠離 0）
    EXPECT_EQ(rounding_divide_by_pot(3, 1), 2);
    EXPECT_EQ(rounding_divide_by_pot(-3, 1), -2);
    EXPECT_EQ(rounding_divide_by_pot(6, 2), 2);    // 1.5 → 2
    EXPECT_EQ(rounding_divide_by_pot(-6, 2), -2);
    EXPECT_EQ(rounding_divide_by_pot(7, 2), 2);    // 1.75 → 2
    EXPECT_EQ(rounding_divide_by_pot(-7, 2), -2);
    EXPECT_EQ(rounding_divide_by_pot(4, 2), 1);    // 剛好整除
    EXPECT_EQ(rounding_divide_by_pot(-4, 2), -1);
}

TEST(Rdbpot, ExponentExtremes) {
    EXPECT_EQ(rounding_divide_by_pot(12345, 0), 12345);
    EXPECT_EQ(rounding_divide_by_pot(-12345, 0), -12345);
    EXPECT_EQ(rounding_divide_by_pot(kMin, 31), -1);  // -1.0
    EXPECT_EQ(rounding_divide_by_pot(kMax, 31), 1);   // 0.99999… → 1
    EXPECT_EQ(rounding_divide_by_pot(-1, 31), 0);
}

TEST(Mbqm, RoundsTwice) {
    // M = 0.25（m = 2^30、s = -1）。5 × 0.25 = 1.25，一次捨入是 1；
    // 規格是兩次：SRDHM(5, 2^30) = 2.5 → 3，RDBPOT(3, 1) = 1.5 → 2。
    EXPECT_EQ(multiply_by_quantized_multiplier(5, kHalf, -1), 2);
    EXPECT_EQ(multiply_by_quantized_multiplier(-5, kHalf, -1), -1);  // -2.5 → -2，-1.0 → -1
    EXPECT_EQ(multiply_by_quantized_multiplier(6, kHalf, -1), 2);    // 1.5：兩種都是 2
    EXPECT_EQ(multiply_by_quantized_multiplier(1000, kHalf, 0), 500);
}

TEST(Mbqm, LeftShiftAndItsSaturation) {
    EXPECT_EQ(multiply_by_quantized_multiplier(1000, kHalf, 1), 1000);  // ×2 再 ×0.5
    // 規格第 3.3 節：x × 2^left 超出 int32 時先夾住（TFLite 在這裡是未定義行為）
    EXPECT_EQ(multiply_by_quantized_multiplier(kHalf, kHalf, 2), 1073741824);
    EXPECT_EQ(multiply_by_quantized_multiplier(-kHalf, kHalf, 2), -1073741824);
    EXPECT_EQ(multiply_by_quantized_multiplier(kMax, kMax, 30), 2147483646);
}

TEST(Mbqm, LargestRightShift) {
    EXPECT_EQ(multiply_by_quantized_multiplier(kMax, kMax, -31), 1);
    EXPECT_EQ(multiply_by_quantized_multiplier(kMin, kMax, -31), -1);
    EXPECT_EQ(multiply_by_quantized_multiplier(123456, kHalf, -31), 0);
}

TEST(Requantize, AddsZeroPointThenSaturates) {
    EXPECT_EQ(requantize(5, kHalf, -1, 10), 12);         // MBQM = 2，+10
    EXPECT_EQ(requantize(1000, kHalf, 0, 0), 127);       // 500 → 夾到 127
    EXPECT_EQ(requantize(-1000, kHalf, 0, 0), -128);     // -500 → 夾到 -128
    EXPECT_EQ(requantize(254, kHalf, 0, 0), 127);        // 127 剛好
    EXPECT_EQ(requantize(256, kHalf, 0, 0), 127);        // 128 → 127
    EXPECT_EQ(requantize(-256, kHalf, 0, 0), -128);      // -128 剛好
    EXPECT_EQ(requantize(-258, kHalf, 0, 0), -128);      // -129 → -128
    EXPECT_EQ(requantize(kMax, kMax, 30, 127), 127);     // MBQM 接近 2^31，加零點不能溢位
    EXPECT_EQ(requantize(kMin, kMax, 30, -128), -128);
}

TEST(Requantize, ActivationRange) {
    // ReLU：下限是輸出的零點（實數 0）
    EXPECT_EQ(requantize(-100, kHalf, 0, -5, -5, 127), -5);
    EXPECT_EQ(requantize(100, kHalf, 0, -5, -5, 127), 45);
}

TEST(QuantizeMultiplier, PowersOfTwoAndOrdinaryValues) {
    EXPECT_EQ(quantize_multiplier(0.0), (npu::QuantizedMultiplier{0, 0}));
    EXPECT_EQ(quantize_multiplier(0.5), (npu::QuantizedMultiplier{kHalf, 0}));
    EXPECT_EQ(quantize_multiplier(0.25), (npu::QuantizedMultiplier{kHalf, -1}));
    EXPECT_EQ(quantize_multiplier(1.0), (npu::QuantizedMultiplier{kHalf, 1}));
    EXPECT_EQ(quantize_multiplier(0.75), (npu::QuantizedMultiplier{1610612736, 0}));
}

TEST(QuantizeMultiplier, RoundingAndLimits) {
    // q × 2^31 剛好是 .5：std::round 遠離 0（Python 的 round 會給偶數 2^30）
    EXPECT_EQ(quantize_multiplier(0.5 + std::ldexp(1.0, -32)), (npu::QuantizedMultiplier{kHalf + 1, 0}));
    // 進位到 2^31：放不進 int32，改成 2^30、位移加 1
    EXPECT_EQ(quantize_multiplier(1.0 - std::ldexp(1.0, -40)), (npu::QuantizedMultiplier{kHalf, 1}));
    EXPECT_EQ(quantize_multiplier(std::ldexp(1.0, -32)), (npu::QuantizedMultiplier{kHalf, -31}));  // 最小的非 0
    EXPECT_EQ(quantize_multiplier(std::ldexp(1.0, -40)), (npu::QuantizedMultiplier{0, 0}));        // 太小：當成 0
}

TEST(QuantizeMultiplier, LargeScalesSaturateTheShift) {
    // 規格第 4 節：位移超過 30 時夾成 (2^31 − 1, 30)，MBQM 的位移才一定在 [−31, 30]
    EXPECT_EQ(quantize_multiplier(std::ldexp(1.0, 30)), (npu::QuantizedMultiplier{kMax, 30}));
    EXPECT_EQ(quantize_multiplier(std::ldexp(1.0, 40)), (npu::QuantizedMultiplier{kMax, 30}));
    EXPECT_EQ(quantize_multiplier(std::ldexp(0.75, 30)), (npu::QuantizedMultiplier{1610612736, 30}));  // 剛好 30
}

TEST(QuantizeMultiplier, RejectsNegativeAndNonFinite) {
    EXPECT_THROW(quantize_multiplier(-0.5), std::invalid_argument);
    EXPECT_THROW(quantize_multiplier(std::numeric_limits<double>::infinity()), std::invalid_argument);
    EXPECT_THROW(quantize_multiplier(std::nan("")), std::invalid_argument);
}

TEST(Requantize, RejectsArgumentsOutsideTheSpec) {
    EXPECT_THROW(rounding_divide_by_pot(5, 32), std::invalid_argument);
    EXPECT_THROW(rounding_divide_by_pot(5, -1), std::invalid_argument);
    EXPECT_THROW(multiply_by_quantized_multiplier(5, kHalf, -32), std::invalid_argument);
    EXPECT_THROW(multiply_by_quantized_multiplier(5, kHalf, 31), std::invalid_argument);
    EXPECT_THROW(requantize(5, kHalf, 0, 0, -128, 255), std::invalid_argument);  // 上限超出 int8
    EXPECT_THROW(requantize(5, kHalf, 0, 0, -129, 127), std::invalid_argument);
    EXPECT_THROW(requantize(5, kHalf, 0, 0, 10, 5), std::invalid_argument);      // 下限大於上限
}

TEST(QuantParams, Activation) {
    EXPECT_TRUE(npu::is_valid_activation({{0.1f}, {-128}, -1}));
    EXPECT_TRUE(npu::is_valid_activation({{0.1f}, {127}, -1}));
    EXPECT_FALSE(npu::is_valid_activation({{0.1f}, {128}, -1}));
    EXPECT_FALSE(npu::is_valid_activation({{0.1f}, {-129}, -1}));
    EXPECT_FALSE(npu::is_valid_activation({{0.0f}, {0}, -1}));
    EXPECT_FALSE(npu::is_valid_activation({{-0.1f}, {0}, -1}));
    EXPECT_FALSE(npu::is_valid_activation({{std::nanf("")}, {0}, -1}));
    EXPECT_FALSE(npu::is_valid_activation({{0.1f, 0.2f}, {0, 0}, 0}));  // 活化值只能 per-tensor
    EXPECT_FALSE(npu::is_valid_activation({{0.1f}, {0, 0}, -1}));       // 個數對不上
}

TEST(QuantParams, Weight) {
    EXPECT_TRUE(npu::is_valid_weight({{0.1f, 0.2f, 0.3f}, {0, 0, 0}, 0}, 3));
    EXPECT_TRUE(npu::is_valid_weight({{0.1f}, {0}, -1}, 3));  // 整個張量一個 scale 也可以
    EXPECT_FALSE(npu::is_valid_weight({{0.1f, 0.2f, 0.3f}, {0, 1, 0}, 0}, 3));  // 權重是對稱的
    EXPECT_FALSE(npu::is_valid_weight({{0.1f, 0.2f}, {0, 0}, 0}, 3));          // 每個通道一個
    EXPECT_FALSE(npu::is_valid_weight({{0.1f, 0.0f, 0.3f}, {0, 0, 0}, 0}, 3));
    EXPECT_FALSE(npu::is_valid_weight({{}, {}, 0}, 0));  // 沒有通道
}

}  // namespace
