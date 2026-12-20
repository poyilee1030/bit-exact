// depthwise 卷積（Step 12）：每個輸入通道各自卷積；depth multiplier 讓一個輸入通道產生多個輸出通道。
#include <gtest/gtest.h>

#include <cstdint>
#include <stdexcept>

#include "bitexact/npu/conv.h"

namespace npu = bitexact::npu;
using npu::ConvParams;
using npu::Padding;
using npu::Shape;
using npu::Tensor;

namespace {

ConvParams unit_params(int channels, int32_t in_zp, Padding pad = Padding::Valid) {
    // M = 2^-1 × 2：(m, s) = (2^30, 1)，也就是 × 1：輸出直接是累加器（加 zero point 0）
    ConvParams p;
    p.padding = pad;
    p.input_zero_point = in_zp;
    p.output_multiplier.assign(static_cast<size_t>(channels), 1 << 30);
    p.output_shift.assign(static_cast<size_t>(channels), 1);
    return p;
}

TEST(Depthwise, ChannelsStaySeparate) {
    // 輸入 1×1×2×2：通道 0 是 [1, 2]、通道 1 是 [10, 20]；濾波器 1×1×2×2：通道 0 是 [1, 1]、通道 1 是 [2, 3]
    // 輸出 1×1×1×2：通道 0 = 1 + 2 = 3；通道 1 = 20 + 60 = 80（不混通道）
    Tensor<int8_t> in(Shape{1, 1, 2, 2});
    in.at(0, 0, 0, 0) = 1;
    in.at(0, 0, 1, 0) = 2;
    in.at(0, 0, 0, 1) = 10;
    in.at(0, 0, 1, 1) = 20;
    Tensor<int8_t> w(Shape{1, 1, 2, 2});
    w.at(0, 0, 0, 0) = 1;
    w.at(0, 0, 1, 0) = 1;
    w.at(0, 0, 0, 1) = 2;
    w.at(0, 0, 1, 1) = 3;
    const Tensor<int8_t> out = npu::depthwise_conv2d(in, w, {}, unit_params(2, 0));
    ASSERT_EQ(out.shape(), (Shape{1, 1, 1, 2}));
    EXPECT_EQ(out.at(0, 0, 0, 0), 3);
    EXPECT_EQ(out.at(0, 0, 0, 1), 80);
}

TEST(Depthwise, DepthMultiplierOrder) {
    // 2 個輸入通道 × multiplier 3 = 6 個輸出通道：oc = ic × 3 + j。1×1 濾波器，權重 = oc + 1。
    // 輸入通道 0 = 1、通道 1 = 2 → 輸出 [1×1, 1×2, 1×3, 2×4, 2×5, 2×6]
    Tensor<int8_t> in(Shape{1, 1, 1, 2});
    in.at(0, 0, 0, 0) = 1;
    in.at(0, 0, 0, 1) = 2;
    Tensor<int8_t> w(Shape{1, 1, 1, 6});
    for (int oc = 0; oc < 6; ++oc) w.at(0, 0, 0, oc) = static_cast<int8_t>(oc + 1);
    ConvParams p = unit_params(6, 0);
    p.depth_multiplier = 3;
    const Tensor<int8_t> out = npu::depthwise_conv2d(in, w, {}, p);
    ASSERT_EQ(out.shape(), (Shape{1, 1, 1, 6}));
    const int want[6] = {1, 2, 3, 8, 10, 12};
    for (int oc = 0; oc < 6; ++oc) EXPECT_EQ(out.at(0, 0, 0, oc), want[oc]) << oc;
}

TEST(Depthwise, PaddingContributesTheZeroPoint) {
    // 2×2 輸入全是 7、zero point 7（實數全是 0）；3×3 全 1、SAME：每個輸出都應該是 0
    Tensor<int8_t> in(Shape{1, 2, 2, 1});
    for (auto& v : in.data()) v = 7;
    Tensor<int8_t> w(Shape{1, 3, 3, 1});
    for (auto& v : w.data()) v = 1;
    Tensor<int32_t> acc(Shape{1, 1, 1, 1});
    const Tensor<int8_t> out = npu::depthwise_conv2d(in, w, {}, unit_params(1, 7, Padding::Same), &acc);
    ASSERT_EQ(out.shape(), (Shape{1, 2, 2, 1}));
    for (int32_t a : acc.data()) EXPECT_EQ(a, 0);
}

TEST(Depthwise, RejectsInconsistentArguments) {
    Tensor<int8_t> in(Shape{1, 3, 3, 2});
    ConvParams p = unit_params(4, 0);
    p.depth_multiplier = 2;
    EXPECT_NO_THROW(npu::depthwise_conv2d(in, Tensor<int8_t>(Shape{1, 3, 3, 4}), {}, p));
    EXPECT_THROW(npu::depthwise_conv2d(in, Tensor<int8_t>(Shape{1, 3, 3, 3}), {}, p), std::invalid_argument);
    EXPECT_THROW(npu::depthwise_conv2d(in, Tensor<int8_t>(Shape{2, 3, 3, 4}), {}, p), std::invalid_argument);
    p.depth_multiplier = 0;
    EXPECT_THROW(npu::depthwise_conv2d(in, Tensor<int8_t>(Shape{1, 3, 3, 4}), {}, p), std::invalid_argument);
}

}  // namespace
