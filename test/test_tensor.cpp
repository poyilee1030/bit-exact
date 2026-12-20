// Tensor（Step 11）：形狀、兩種記憶體排列、座標的範圍檢查。docs/quant-spec.md 第 5 節。
#include <gtest/gtest.h>

#include <cstdint>
#include <stdexcept>

#include "bitexact/npu/tensor.h"

using bitexact::npu::Layout;
using bitexact::npu::Shape;
using bitexact::npu::Tensor;

namespace {

TEST(Tensor, StartsAsZerosWithTheRightSize) {
    Tensor<int8_t> t(Shape{2, 3, 4, 5});
    EXPECT_EQ(t.data().size(), 120u);
    for (int8_t v : t.data()) EXPECT_EQ(v, 0);
    EXPECT_EQ(t.layout(), Layout::NHWC);
    EXPECT_THROW(Tensor<int8_t>(Shape{1, 0, 4, 5}), std::invalid_argument);
}

TEST(Tensor, NhwcOffsets) {
    // 最後一維（C）相鄰：((n × H + h) × W + w) × C + c
    const Tensor<int8_t> t(Shape{2, 3, 4, 5}, Layout::NHWC);
    EXPECT_EQ(t.offset(0, 0, 0, 0), 0u);
    EXPECT_EQ(t.offset(0, 0, 0, 1), 1u);
    EXPECT_EQ(t.offset(0, 0, 1, 0), 5u);
    EXPECT_EQ(t.offset(0, 1, 0, 0), 20u);
    EXPECT_EQ(t.offset(1, 0, 0, 0), 60u);
    EXPECT_EQ(t.offset(1, 2, 3, 4), 119u);
}

TEST(Tensor, NchwOffsets) {
    // W 相鄰：((n × C + c) × H + h) × W + w
    const Tensor<int8_t> t(Shape{2, 3, 4, 5}, Layout::NCHW);
    EXPECT_EQ(t.offset(0, 0, 0, 1), 12u);
    EXPECT_EQ(t.offset(0, 0, 1, 0), 1u);
    EXPECT_EQ(t.offset(0, 1, 0, 0), 4u);
    EXPECT_EQ(t.offset(1, 0, 0, 0), 60u);
    EXPECT_EQ(t.offset(1, 2, 3, 4), 119u);
}

TEST(Tensor, CoordinatesOutOfRangeThrow) {
    Tensor<int32_t> t(Shape{1, 2, 2, 3});
    EXPECT_THROW(t.at(1, 0, 0, 0), std::out_of_range);
    EXPECT_THROW(t.at(0, -1, 0, 0), std::out_of_range);
    EXPECT_THROW(t.at(0, 0, 2, 0), std::out_of_range);
    EXPECT_THROW(t.at(0, 0, 0, 3), std::out_of_range);
    t.at(0, 1, 1, 2) = -7;
    EXPECT_EQ(t.data().back(), -7);
}

}  // namespace
