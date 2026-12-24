// 卷積的向量（Step 12）：C++ 功能模型 vs NumPy 參考實作（scripts/golden/conv.py），卷積與 depthwise 各 1000 組。
// 同一份向量也拿來驗 NPU 的架構模型（Step 15，mac_array.h）：一個週期一個週期地走，結果要一樣。
//
// 向量檔由 scripts/gen_conv_vectors.py 產生（格式見它的開頭）。不同時印出第一個不同的輸出座標 (n, y, x, c)、
// 兩邊的累加器（int32）與輸出（int8）：累加器就不同是累加錯（例如 padding），累加器相同、輸出不同是再量化錯。
#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <sstream>
#include <string>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/mac_array.h"
#include "conv_vectors.h"

namespace npu = bitexact::npu;
using npu::Shape;
using npu::Tensor;

namespace {

std::string where(const Shape& s, size_t i) {
    std::ostringstream o;  // NHWC 的第 i 個 → (n, y, x, c)
    const auto c = static_cast<size_t>(s.c), w = static_cast<size_t>(s.w), h = static_cast<size_t>(s.h);
    o << "(n=" << i / (c * w * h) << ", y=" << i / (c * w) % h << ", x=" << i / c % w << ", c=" << i % c << ")";
    return o.str();
}

void check_file(const char* name, const char* magic, bool depthwise, bool cycle = false) {
    uint32_t cases = 0, bad_cases = 0;
    const auto check = [&](uint32_t k, const bitexact::test::ConvCase& c) {
        ++cases;
        Tensor<int32_t> acc(Shape{1, 1, 1, 1});
        Tensor<int8_t> out(Shape{1, 1, 1, 1});
        try {
            const npu::NpuConfig cfg;  // N = 8、緩衝區 8 KiB：放不下時照規格第 8 節切塊
            if (cycle)
                out = depthwise ? npu::cycle_depthwise_conv2d(c.input, c.weights, c.bias, c.p, cfg, nullptr, &acc)
                                : npu::cycle_conv2d(c.input, c.weights, c.bias, c.p, cfg, nullptr, &acc);
            else
                out = depthwise ? npu::depthwise_conv2d(c.input, c.weights, c.bias, c.p, &acc)
                                : npu::conv2d(c.input, c.weights, c.bias, c.p, &acc);
        } catch (const std::exception& e) {
            ADD_FAILURE() << name << " 第 " << k << " 組：C++ 丟出例外：" << e.what();
            ++bad_cases;
            return;
        }
        if (!(out.shape() == c.out_shape)) {
            if (bad_cases == 0) ADD_FAILURE() << name << " 第 " << k << " 組：輸出形狀不同";
            ++bad_cases;
            return;
        }
        for (size_t i = 0; i < c.out.size(); ++i) {
            if (acc.data()[i] == c.acc[i] && out.data()[i] == c.out[i]) continue;
            const Shape &in = c.input.shape(), &w = c.weights.shape();
            if (bad_cases == 0)
                ADD_FAILURE() << name << " 第一個不同：第 " << k << " 組、輸出座標 " << where(c.out_shape, i)
                              << "\n  形狀：輸入 " << in.h << "×" << in.w << "×" << in.c << "、濾波器 "
                              << w.h << "×" << w.w << "、stride " << c.p.stride_h << "×" << c.p.stride_w << "、"
                              << (c.p.padding == npu::Padding::Same ? "SAME" : "VALID") << "、輸入 zero point "
                              << c.p.input_zero_point
                              << "\n  累加器：C++ " << acc.data()[i] << "，NumPy " << c.acc[i]
                              << "\n  輸出：  C++ " << int{out.data()[i]} << "，NumPy " << int{c.out[i]};
            ++bad_cases;
            break;
        }
    };
    ASSERT_NO_THROW(bitexact::test::for_each_conv_case(name, magic, depthwise, check));
    EXPECT_EQ(bad_cases, 0u) << name << "：" << bad_cases << " 組有不同（共 " << cases << " 組）";
}

TEST(ConvVectors, Conv2dMatchesTheNumpyReference) { check_file("conv.bin", "BXCV", false); }
TEST(ConvVectors, DepthwiseMatchesTheNumpyReference) { check_file("dwconv.bin", "BXDW", true); }
TEST(CycleVectors, Conv2dMatchesTheNumpyReference) { check_file("conv.bin", "BXCV", false, true); }
TEST(CycleVectors, DepthwiseMatchesTheNumpyReference) { check_file("dwconv.bin", "BXDW", true, true); }

}  // namespace
