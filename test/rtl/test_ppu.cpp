// rtl/ppu.sv：最大、平均、ReLU。輸出和功能模型相同，每個輸出剛好寫一次，週期數等於規格第 5 節的公式。
#include <gtest/gtest.h>

#include <Vppu.h>

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "bitexact/npu/layer_config.h"
#include "bitexact/npu/layers.h"
#include "bitexact/npu/tiling.h"
#include "layer_dut.h"

namespace {
namespace npu = bitexact::npu;
using bitexact::rtl_test::ClockedDut;
using npu::LayerType;
using npu::Shape;
using npu::Tensor;

class Ppu {
  public:
    explicit Ppu(const std::string& name) : dut_(name) {
        dut_->start = 0;
        dut_->rst_n = 0;
        dut_.tick();
        dut_->rst_n = 1;
    }
    // 測試扮演緩衝區：它給位址，2 個週期之後把值放上來；寫出來的收在 out。
    bool matches(const npu::Layer& L, const Tensor<int8_t>& input, const Tensor<int8_t>& want) {
        const npu::LayerGeometry g = npu::layer_geometry(L, input);
        const npu::LayerConfig c = npu::layer_config(L, g);
        const int window = g.fh * g.fw + (L.type == LayerType::AvgPool ? 8 : 0);  // 平均：看完窗口之後 8 個週期做除法
        const uint64_t cycles = static_cast<uint64_t>(g.oh * g.ow) * static_cast<uint64_t>(window) *
                                static_cast<uint64_t>((g.cin + 7) / 8) + 2;  // 規格第 5 節：給了位址，2 個週期之後值才到
        bitexact::rtl_test::set_window(*dut_, c);
        dut_->average = c.average;
        dut_->filter_h = static_cast<uint16_t>(c.filter_h);
        dut_->out_h = static_cast<uint16_t>(c.out_h);
        dut_->channels = static_cast<uint16_t>(c.out_channels);
        dut_->act_min = static_cast<uint8_t>(c.act_min);
        dut_->act_max = static_cast<uint8_t>(c.act_max);
        std::vector<int> out(want.data().size(), 999), writes(out.size(), 0);
        dut_->start = 1;
        dut_.tick();
        dut_->start = 0;
        uint64_t t = 0;
        uint8_t coming[2][8] = {};
        for (bool done = false; !done && t < cycles + 100; ++t) {
            dut_.settle();
            for (size_t i = 0; i < 8; ++i) {
                dut_->ibuf_data[i] = coming[t % 2][i];  // 兩個週期之前的位址
                const size_t at = dut_->ibuf_addr[i];
                coming[t % 2][i] = static_cast<uint8_t>(at < input.data().size() ? input.data()[at] : 0x7F);
            }
            dut_.settle();
            for (size_t i = 0; i < 8; ++i) {
                if (!dut_->obuf_we[i]) continue;
                const size_t at = (dut_->obuf_addr + i) % 8192;
                if (at >= out.size()) {
                    ADD_FAILURE() << "第一個不同：週期 " << t << " 寫到輸出範圍以外的位址 " << at;
                    return false;
                }
                out[at] = static_cast<int8_t>(dut_->obuf_data[i]);
                ++writes[at];
            }
            done = dut_->done;
            dut_.tick();
        }
        const Shape& s = want.shape();
        for (size_t i = 0; i < out.size(); ++i) {
            if (writes[i] == 1 && out[i] == want.data()[i]) continue;
            const auto C = static_cast<size_t>(s.c), W = static_cast<size_t>(s.w);
            ADD_FAILURE() << "第一個不同：輸出座標 (y=" << i / (C * W) << ", x=" << i / C % W << ", c=" << i % C << ")：RTL " << out[i]
                          << "，模型 " << int{want.data()[i]} << "；寫了 " << writes[i] << " 次\n  " << npu::layer_name(L.type) << "：輸入 "
                          << g.h << "×" << g.w << "×" << g.cin << "、濾波器 " << g.fh << "×" << g.fw << "、stride " << g.stride_h << "×"
                          << g.stride_w;
            return false;
        }
        EXPECT_EQ(t, cycles) << "規格第 5 節的公式";
        return t == cycles;
    }

  private:
    ClockedDut<Vppu> dut_;
};

npu::Layer pool(LayerType type, int fh, int fw, int sh, int sw, npu::Padding padding, int lo = -128, int hi = 127) {
    npu::Layer L;
    L.type = type;
    L.pool.filter_h = fh;
    L.pool.filter_w = fw;
    L.pool.stride_h = sh;
    L.pool.stride_w = sw;
    L.pool.padding = padding;
    L.pool.act_min = lo;
    L.pool.act_max = hi;
    return L;
}

// 規格 8.1 的例子：.5 往離 0 遠的方向進位。
TEST(Ppu, AverageRoundsHalfAwayFromZero) {
    Ppu ppu("ppu_Rounding");
    const npu::Layer L = pool(LayerType::AvgPool, 2, 2, 2, 2, npu::Padding::Valid);
    const auto one = [&](std::vector<int8_t> x, int8_t want) {
        Tensor<int8_t> in(Shape{1, 2, 2, 1}), out(Shape{1, 1, 1, 1});
        in.data() = std::move(x);
        out.data()[0] = want;
        return ppu.matches(L, in, out);
    };
    EXPECT_TRUE(one({1, 1, 0, 0}, 1)) << "2 ÷ 4 = 0.5 → 1";
    EXPECT_TRUE(one({-1, -1, 0, 0}, -1)) << "−2 ÷ 4 = −0.5 → −1";
    EXPECT_TRUE(one({1, 0, 0, 0}, 0)) << "0.25 → 0";
    EXPECT_TRUE(one({-3, -3, 0, 0}, -2)) << "−1.5 → −2";
    EXPECT_TRUE(one({-128, -128, -128, -128}, -128));
}

// 3×3 same 的角落：9 格裡只有 4 格在圖裡，除以 4 不是除以 9。
TEST(Ppu, PaddingIsNotCounted) {
    Ppu ppu("ppu_Padding");
    Tensor<int8_t> in(Shape{1, 3, 3, 1});
    std::fill(in.data().begin(), in.data().end(), int8_t{-90});
    const Tensor<int8_t> want = in;  // 全部一樣：平均、最大都還是 −90
    EXPECT_TRUE(ppu.matches(pool(LayerType::AvgPool, 3, 3, 1, 1, npu::Padding::Same), in, want));
    EXPECT_TRUE(ppu.matches(pool(LayerType::MaxPool, 3, 3, 1, 1, npu::Padding::Same), in, want));
}

// 整張圖一個窗口：個數最大、總和的絕對值最大時，除法的每個位元都還放得下；商的 8 個位元都用得到（128 = 1000_0000）。
TEST(Ppu, LargestWindow) {
    Ppu ppu("ppu_Largest");
    std::mt19937_64 rng(56);
    const npu::Layer L = pool(LayerType::AvgPool, 64, 128, 1, 1, npu::Padding::Valid);  // 8192 格：剛好裝滿 IBUF
    for (const int v : {-128, 127, 0}) {
        Tensor<int8_t> in(Shape{1, 64, 128, 1}), out(Shape{1, 1, 1, 1});
        for (auto& x : in.data()) x = static_cast<int8_t>(v ? v : static_cast<int>(rng() % 256) - 128);
        out.data()[0] = v ? static_cast<int8_t>(v) : npu::avg_pool(in, L.pool).data()[0];
        EXPECT_TRUE(ppu.matches(L, in, out)) << v;
    }
}

TEST(Ppu, RandomLayers) {
    Ppu ppu("ppu_Random");
    std::mt19937_64 rng(25);
    const auto in = [&](int lo, int hi) { return lo + static_cast<int>(rng() % static_cast<uint64_t>(hi - lo + 1)); };
    int kinds[3] = {}, skipped = 0;
    for (int i = 0; i < 1500; ++i) {
        const Shape s{1, in(1, 12), in(1, 12), in(1, 20)};
        Tensor<int8_t> x(s);
        const int spread = i % 3 ? 127 : 3;  // 三分之一用很小的值：.5 的情況才夠多
        for (auto& v : x.data()) v = static_cast<int8_t>(in(-spread, spread));
        const int lo = in(0, 3) ? -128 : in(-20, 0), hi = in(0, 3) ? 127 : in(0, 20);
        const auto pad = in(0, 1) ? npu::Padding::Same : npu::Padding::Valid;
        npu::Layer L = pool(i % 2 ? LayerType::AvgPool : LayerType::MaxPool, in(1, 5), in(1, 5), in(1, 4), in(1, 4), pad, lo, hi);
        if (i % 5 == 4) {
            L = npu::Layer{};
            L.type = LayerType::Relu;
            L.relu_zero_point = in(-128, 127);
        } else if (pad == npu::Padding::Valid && (L.pool.filter_h > s.h || L.pool.filter_w > s.w)) {
            ++skipped;
            continue;
        }
        const Tensor<int8_t> want = L.type == LayerType::Relu      ? npu::relu(x, L.relu_zero_point)
                                    : L.type == LayerType::AvgPool ? npu::avg_pool(x, L.pool)
                                                                   : npu::max_pool(x, L.pool);
        ASSERT_TRUE(ppu.matches(L, x, want)) << "第 " << i << " 組";
        ++kinds[L.type == LayerType::Relu ? 2 : L.type == LayerType::AvgPool ? 1 : 0];
    }
    std::cout << "最大 " << kinds[0] << "、平均 " << kinds[1] << "、ReLU " << kinds[2] << " 組；濾波器比圖大而略過 " << skipped << " 組\n";
}
}  // namespace
