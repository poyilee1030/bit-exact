// 池化、ReLU、全連接（Step 13）。期待值照 docs/quant-spec.md 第 8 節手算。
#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>
#include <stdexcept>
#include <vector>

#include "bitexact/npu/layers.h"

namespace npu = bitexact::npu;
using npu::Padding;
using npu::PoolParams;
using npu::Shape;
using npu::Tensor;

namespace {

Tensor<int8_t> make(Shape s, std::initializer_list<int> v) {
    Tensor<int8_t> t(s);
    size_t i = 0;
    for (int x : v) t.data()[i++] = static_cast<int8_t>(x);
    return t;
}

TEST(MaxPool, TwoByTwoStrideTwo) {
    const auto in = make(Shape{1, 2, 4, 1}, {1, -5, 3, 7, 2, 0, -8, -9});
    const auto out = npu::max_pool(in, PoolParams{});
    ASSERT_EQ(out.shape(), (Shape{1, 1, 2, 1}));
    EXPECT_EQ(out.at(0, 0, 0, 0), 2);
    EXPECT_EQ(out.at(0, 0, 1, 0), 7);
}

TEST(MaxPool, PaddingIsNotPartOfTheWindow) {
    // 全是 -100、SAME、3×3 stride 1：邊緣的窗口只看圖裡的點，所以還是 -100（不是補進來的任何值）
    Tensor<int8_t> in(Shape{1, 2, 2, 1});
    for (auto& v : in.data()) v = -100;
    const auto out = npu::max_pool(in, PoolParams{3, 3, 1, 1, Padding::Same});
    ASSERT_EQ(out.shape(), (Shape{1, 2, 2, 1}));
    for (int8_t v : out.data()) EXPECT_EQ(v, -100);
}

TEST(MaxPool, ActivationRange) {
    const auto in = make(Shape{1, 2, 2, 1}, {-50, -60, -70, -80});
    PoolParams p;
    p.act_min = -10;  // ReLU（zero point -10）
    EXPECT_EQ(npu::max_pool(in, p).at(0, 0, 0, 0), -10);
}

TEST(AvgPool, RoundsHalfAwayFromZero) {
    // sum = 2、count = 4 → 0.5 → 1；sum = -2 → -0.5 → -1；sum = 6 → 1.5 → 2；sum = -6 → -2
    EXPECT_EQ(npu::avg_pool(make(Shape{1, 2, 2, 1}, {1, 1, 0, 0}), PoolParams{}).at(0, 0, 0, 0), 1);
    EXPECT_EQ(npu::avg_pool(make(Shape{1, 2, 2, 1}, {-1, -1, 0, 0}), PoolParams{}).at(0, 0, 0, 0), -1);
    EXPECT_EQ(npu::avg_pool(make(Shape{1, 2, 2, 1}, {3, 3, 0, 0}), PoolParams{}).at(0, 0, 0, 0), 2);
    EXPECT_EQ(npu::avg_pool(make(Shape{1, 2, 2, 1}, {-3, -3, 0, 0}), PoolParams{}).at(0, 0, 0, 0), -2);
    EXPECT_EQ(npu::avg_pool(make(Shape{1, 2, 2, 1}, {1, 0, 0, 0}), PoolParams{}).at(0, 0, 0, 0), 0);  // 0.25
}

TEST(AvgPool, EdgeWindowsDivideByTheirOwnCount) {
    // 3×3 輸入、SAME、3×3 stride 1：角落的窗口只有 4 個圖裡的點
    // 輸入 [[8, 0, 0], [0, 0, 0], [0, 0, 0]]：角落 8 / 4 = 2；正中間 8 / 9 = 0.89 → 1
    Tensor<int8_t> in(Shape{1, 3, 3, 1});
    in.at(0, 0, 0, 0) = 8;
    const auto out = npu::avg_pool(in, PoolParams{3, 3, 1, 1, Padding::Same});
    EXPECT_EQ(out.at(0, 0, 0, 0), 2);
    EXPECT_EQ(out.at(0, 1, 1, 0), 1);
    EXPECT_EQ(out.at(0, 0, 1, 0), 1);  // 邊：6 個點，8 / 6 = 1.33 → 1
    EXPECT_EQ(out.at(0, 2, 2, 0), 0);  // 遠的角：4 個 0
}

TEST(AvgPool, ChannelsStaySeparate) {
    const auto in = make(Shape{1, 1, 2, 2}, {10, -10, 20, -20});
    const auto out = npu::avg_pool(in, PoolParams{1, 2, 1, 2});
    EXPECT_EQ(out.at(0, 0, 0, 0), 15);
    EXPECT_EQ(out.at(0, 0, 0, 1), -15);
}

TEST(Pool, RejectsBadParameters) {
    Tensor<int8_t> in(Shape{1, 2, 2, 1});
    EXPECT_THROW(npu::max_pool(in, PoolParams{3, 3, 1, 1, Padding::Valid}), std::invalid_argument);  // 輸出是空的
    EXPECT_THROW(npu::avg_pool(in, PoolParams{2, 2, 0, 1}), std::invalid_argument);                 // stride 0
    EXPECT_THROW(npu::avg_pool(in, PoolParams{0, 2, 1, 1}), std::invalid_argument);                 // 濾波器 0
    PoolParams bad;
    bad.act_min = 10;
    bad.act_max = 5;
    EXPECT_THROW(npu::max_pool(in, bad), std::invalid_argument);
}

TEST(Relu, ClampsAtTheZeroPoint) {
    const auto in = make(Shape{1, 1, 1, 5}, {-128, -11, -10, -9, 127});
    const auto out = npu::relu(in, -10);
    const int want[5] = {-10, -10, -10, -9, 127};
    for (int c = 0; c < 5; ++c) EXPECT_EQ(out.at(0, 0, 0, c), want[c]) << c;
    EXPECT_THROW(npu::relu(in, 128), std::invalid_argument);
}

TEST(FullyConnected, FlattensInNhwcOrder) {
    // 輸入 1×1×2×2 = [a0 b0 a1 b1]（NHWC：通道相鄰）= [1, 2, 3, 4]，zero point 1 → [0, 1, 2, 3]
    // 權重 [[1, 10, 100, 0], [0, 0, 0, 1]]：輸出 0 = 0 + 10 + 200 + 0 = 210，+ bias -10 = 200；輸出 1 = 3
    const auto in = make(Shape{1, 1, 2, 2}, {1, 2, 3, 4});
    const auto w = make(Shape{2, 1, 1, 4}, {1, 10, 100, 0, 0, 0, 0, 1});
    npu::ConvParams p;
    p.input_zero_point = 1;
    p.output_zero_point = 0;
    p.output_multiplier = {1 << 30, 1 << 30};  // × 0.5
    p.output_shift = {0, 0};
    Tensor<int32_t> acc(Shape{1, 1, 1, 1});
    const auto out = npu::fully_connected(in, w, {-10, 0}, p, &acc);
    ASSERT_EQ(out.shape(), (Shape{1, 1, 1, 2}));
    EXPECT_EQ(acc.at(0, 0, 0, 0), 200);
    EXPECT_EQ(acc.at(0, 0, 0, 1), 3);
    EXPECT_EQ(out.at(0, 0, 0, 0), 100);
    EXPECT_EQ(out.at(0, 0, 0, 1), 2);  // 1.5 → 2
}

TEST(FullyConnected, BatchesAreIndependent) {
    const auto in = make(Shape{2, 1, 1, 2}, {1, 2, -3, -4});
    const auto w = make(Shape{1, 1, 1, 2}, {1, 1});
    npu::ConvParams p;
    p.output_multiplier = {1 << 30};
    p.output_shift = {1};  // × 1
    const auto out = npu::fully_connected(in, w, {}, p);
    ASSERT_EQ(out.shape(), (Shape{2, 1, 1, 1}));
    EXPECT_EQ(out.at(0, 0, 0, 0), 3);
    EXPECT_EQ(out.at(1, 0, 0, 0), -7);
}

TEST(FullyConnected, RejectsInconsistentArguments) {
    Tensor<int8_t> in(Shape{1, 2, 2, 1});
    npu::ConvParams p;
    p.output_multiplier = {1 << 30};
    p.output_shift = {0};
    EXPECT_THROW(npu::fully_connected(in, Tensor<int8_t>(Shape{1, 1, 1, 3}), {}, p), std::invalid_argument);  // K
    EXPECT_THROW(npu::fully_connected(in, Tensor<int8_t>(Shape{1, 2, 1, 2}), {}, p), std::invalid_argument);  // 形狀
    EXPECT_THROW(npu::fully_connected(in, Tensor<int8_t>(Shape{2, 1, 1, 4}), {}, p), std::invalid_argument);  // (m, s)
    Tensor<int8_t> w128(Shape{1, 1, 1, 4});
    w128.data()[2] = -128;
    EXPECT_THROW(npu::fully_connected(in, w128, {}, p), std::invalid_argument);
}

}  // namespace
