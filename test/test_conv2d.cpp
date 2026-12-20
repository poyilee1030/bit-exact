// 卷積（Step 12）：手算的小例子、padding 用 zero point、輸出大小的公式、參數的檢查。
// 期待值都照 docs/quant-spec.md 第 7 節手算。
#include <gtest/gtest.h>

#include <cstdint>
#include <stdexcept>
#include <vector>

#include "bitexact/npu/conv.h"

namespace npu = bitexact::npu;
using npu::ConvParams;
using npu::Padding;
using npu::Shape;
using npu::Tensor;

namespace {

constexpr int32_t kHalf = 1 << 30;  // M = 0.5：(m, s) = (2^30, 0)

ConvParams params(int channels, int32_t in_zp, int32_t out_zp, Padding pad = Padding::Valid, int stride = 1) {
    ConvParams p;
    p.stride_h = p.stride_w = stride;
    p.padding = pad;
    p.input_zero_point = in_zp;
    p.output_zero_point = out_zp;
    p.output_multiplier.assign(static_cast<size_t>(channels), kHalf);
    p.output_shift.assign(static_cast<size_t>(channels), 0);
    return p;
}

TEST(Conv2d, HandWorked3x3) {
    // 輸入 1..9、zero point -1：x - zp = 2..10。濾波器全是 1、中間是 2。
    // acc = (2 + 3 + … + 10) + 6 = 60，+ bias 40 = 100；× 0.5 = 50；+ 輸出 zero point 3 = 53
    Tensor<int8_t> in(Shape{1, 3, 3, 1});
    for (int i = 0; i < 9; ++i) in.data()[static_cast<size_t>(i)] = static_cast<int8_t>(i + 1);
    Tensor<int8_t> w(Shape{1, 3, 3, 1});
    for (auto& v : w.data()) v = 1;
    w.at(0, 1, 1, 0) = 2;
    Tensor<int32_t> acc(Shape{1, 1, 1, 1});
    const Tensor<int8_t> out = npu::conv2d(in, w, {40}, params(1, -1, 3), &acc);
    EXPECT_EQ(out.shape(), (Shape{1, 1, 1, 1}));
    EXPECT_EQ(acc.at(0, 0, 0, 0), 100);
    EXPECT_EQ(out.at(0, 0, 0, 0), 53);
}

TEST(Conv2d, PaddingContributesTheZeroPointNotZero) {
    // 輸入全是 10、zero point 5（實數都一樣）；3×3 全 1 的濾波器、SAME padding。
    // 每個在圖裡的點貢獻 10 - 5 = 5；padding 貢獻 0（等於填 zero point）。
    // 中間 9 點 = 45、邊 6 點 = 30、角 4 點 = 20。若 padding 填 0，角會是 20 + 5 × (0 - 5) = -5。
    Tensor<int8_t> in(Shape{1, 3, 3, 1});
    for (auto& v : in.data()) v = 10;
    Tensor<int8_t> w(Shape{1, 3, 3, 1});
    for (auto& v : w.data()) v = 1;
    Tensor<int32_t> acc(Shape{1, 1, 1, 1});
    const Tensor<int8_t> out = npu::conv2d(in, w, {}, params(1, 5, 0, Padding::Same), &acc);
    ASSERT_EQ(acc.shape(), (Shape{1, 3, 3, 1}));
    EXPECT_EQ(acc.at(0, 1, 1, 0), 45);
    EXPECT_EQ(acc.at(0, 0, 1, 0), 30);
    EXPECT_EQ(acc.at(0, 0, 0, 0), 20);
    EXPECT_EQ(acc.at(0, 2, 2, 0), 20);
    EXPECT_EQ(out.at(0, 0, 0, 0), 10);  // 20 × 0.5
    EXPECT_EQ(out.at(0, 1, 1, 0), 23);  // 45 × 0.5 = 22.5 → 23（SRDHM 的 .5 往 +∞）
}

TEST(Conv2d, OutputSizeAndPadding) {
    EXPECT_EQ(npu::conv_output_size(7, 3, 2, Padding::Valid), 3);
    EXPECT_EQ(npu::conv_output_size(7, 3, 2, Padding::Same), 4);
    EXPECT_EQ(npu::conv_padding_before(7, 3, 2, Padding::Same), 1);   // total = 3×2 + 3 - 7 = 2
    EXPECT_EQ(npu::conv_output_size(6, 3, 2, Padding::Same), 3);
    EXPECT_EQ(npu::conv_padding_before(6, 3, 2, Padding::Same), 0);   // total = 1：多的一格在後面
    EXPECT_EQ(npu::conv_padding_before(7, 3, 2, Padding::Valid), 0);
    EXPECT_EQ(npu::conv_output_size(5, 5, 1, Padding::Valid), 1);
    EXPECT_EQ(npu::conv_output_size(4, 5, 1, Padding::Same), 4);      // 濾波器比輸入大也可以（SAME）
    EXPECT_EQ(npu::conv_padding_before(4, 5, 1, Padding::Same), 2);   // total = 3 + 5 - 4 = 4
}

TEST(Conv2d, StrideTwoPicksEveryOtherWindow) {
    // 1×5×1×1 的輸入 [1, 2, 3, 4, 5]、zero point 0；1×1 濾波器 = 2；stride 2 → 輸出 [1, 3, 5] × 2 × 0.5
    Tensor<int8_t> in(Shape{1, 1, 5, 1});
    for (int i = 0; i < 5; ++i) in.at(0, 0, i, 0) = static_cast<int8_t>(i + 1);
    Tensor<int8_t> w(Shape{1, 1, 1, 1});
    w.at(0, 0, 0, 0) = 2;
    ConvParams p = params(1, 0, 0, Padding::Valid, 2);
    p.stride_h = 1;
    const Tensor<int8_t> out = npu::conv2d(in, w, {}, p);
    ASSERT_EQ(out.shape(), (Shape{1, 1, 3, 1}));
    EXPECT_EQ(out.at(0, 0, 0, 0), 1);
    EXPECT_EQ(out.at(0, 0, 1, 0), 3);
    EXPECT_EQ(out.at(0, 0, 2, 0), 5);
}

TEST(Conv2d, PerChannelMultipliers) {
    // 兩個輸出通道、同一個累加器 100：通道 0 × 0.5、通道 1 × 0.25
    Tensor<int8_t> in(Shape{1, 1, 1, 1});
    in.at(0, 0, 0, 0) = 10;
    Tensor<int8_t> w(Shape{2, 1, 1, 1});
    w.at(0, 0, 0, 0) = 10;
    w.at(1, 0, 0, 0) = 10;
    ConvParams p = params(2, 0, 0);
    p.output_shift[1] = -1;
    const Tensor<int8_t> out = npu::conv2d(in, w, {}, p);
    EXPECT_EQ(out.at(0, 0, 0, 0), 50);
    EXPECT_EQ(out.at(0, 0, 0, 1), 25);
}

TEST(Conv2d, RejectsInconsistentArguments) {
    Tensor<int8_t> in(Shape{1, 3, 3, 2});
    Tensor<int8_t> w(Shape{1, 3, 3, 2});
    EXPECT_THROW(npu::conv2d(in, Tensor<int8_t>(Shape{1, 3, 3, 1}), {}, params(1, 0, 0)), std::invalid_argument);
    EXPECT_THROW(npu::conv2d(in, w, {1, 2}, params(1, 0, 0)), std::invalid_argument);      // bias 個數
    EXPECT_THROW(npu::conv2d(in, w, {}, params(2, 0, 0)), std::invalid_argument);          // 乘數個數
    EXPECT_THROW(npu::conv2d(in, Tensor<int8_t>(Shape{1, 4, 3, 2}), {}, params(1, 0, 0)),  // VALID 但濾波器較大
                 std::invalid_argument);
    EXPECT_THROW(npu::conv2d(in, w, {}, params(1, 0, 0, Padding::Valid, 0)), std::invalid_argument);  // stride 0
    EXPECT_THROW(npu::conv2d(in, w, {}, params(1, 200, 0)), std::invalid_argument);        // zero point 超出 int8
    EXPECT_THROW(npu::conv2d(Tensor<int8_t>(Shape{1, 3, 3, 2}, npu::Layout::NCHW), w, {}, params(1, 0, 0)),
                 std::invalid_argument);  // 只收 NHWC
    ConvParams bad = params(1, 0, 0);
    bad.act_min = 50;
    bad.act_max = 10;
    EXPECT_THROW(npu::conv2d(in, w, {2147483647 - 100}, bad), std::invalid_argument);  // 先檢查參數，不是累加器溢位
    bad = params(1, 0, 0);
    bad.output_shift[0] = 31;
    EXPECT_THROW(npu::conv2d(in, w, {}, bad), std::invalid_argument);
    Tensor<int8_t> w128(Shape{1, 3, 3, 2});
    w128.at(0, 1, 1, 1) = -128;  // 規格 7.1：權重對稱，沒有 -128
    EXPECT_THROW(npu::conv2d(in, w128, {}, params(1, 0, 0)), std::invalid_argument);
}

TEST(Conv2d, AccumulatorOverflowIsAnError) {
    // 第 7.4 節：每項最多 127 × 255；bias 接近 2^31 時再加一項就超出 int32
    Tensor<int8_t> in(Shape{1, 1, 1, 1});
    in.at(0, 0, 0, 0) = 127;
    Tensor<int8_t> w(Shape{1, 1, 1, 1});
    w.at(0, 0, 0, 0) = 127;
    EXPECT_THROW(npu::conv2d(in, w, {2147483647 - 100}, params(1, -128, 0)), std::overflow_error);
}

}  // namespace
