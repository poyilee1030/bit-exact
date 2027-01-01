// rtl/addr_gen.sv：第 p 個輸出位置的第 k 個輸入在 IBUF 的哪裡、是不是圖外，和照定義（乘法）重算的相同。
#include <gtest/gtest.h>

#include <Vaddr_gen.h>

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/layer_config.h"
#include "dut.h"
#include "layer_dut.h"

namespace {
namespace npu = bitexact::npu;
using bitexact::rtl_test::ClockedDut;

constexpr int N = 8;
constexpr size_t u(int v) { return static_cast<size_t>(v); }

struct Geometry {
    int h, w, c, fh, fw, stride_h, stride_w;
    npu::Padding padding;
};

npu::LayerGeometry layer(const Geometry& a) {
    npu::LayerGeometry g;
    g.type = npu::LayerType::Conv2d;
    g.h = a.h;
    g.w = a.w;
    g.cin = a.c;
    g.fh = a.fh;
    g.fw = a.fw;
    g.stride_h = a.stride_h;
    g.stride_w = a.stride_w;
    g.oh = npu::conv_output_size(a.h, a.fh, a.stride_h, a.padding);
    g.ow = npu::conv_output_size(a.w, a.fw, a.stride_w, a.padding);
    g.pad_top = npu::conv_padding_before(a.h, a.fh, a.stride_h, a.padding);
    g.pad_left = npu::conv_padding_before(a.w, a.fw, a.stride_w, a.padding);
    return g;
}

// 照引擎的順序走：每一塊 K 先載入 N 個週期、再流過 P 個週期。第 0 列早一個週期：載入的最後一個週期就讀第 0 個窗口。outside 數到幾個圖外的點。
bool matches(ClockedDut<Vaddr_gen>& dut, const Geometry& a, int* outside = nullptr) {
    const npu::LayerGeometry g = layer(a);
    npu::Layer L;
    L.type = g.type;
    const npu::LayerConfig cfg = npu::layer_config(L, g);
    bitexact::rtl_test::set_window(*dut, cfg);
    dut->filter_c = static_cast<uint16_t>(cfg.filter_c);
    dut->loading = 0;
    dut->lead = 0;
    dut->rewind = 1;
    dut.tick();
    dut->rewind = 0;
    for (int k_base = 0; k_base < cfg.dim_k; k_base += N) {
        dut->loading = 1;
        for (int i = 0; i < N; ++i) {
            dut->lane = static_cast<uint8_t>(i);
            if (i < N - 1) dut.tick();
        }
        for (int t = -1; t < cfg.dim_p; ++t) {  // t = −1 是載入的最後一個週期
            dut->loading = t < 0;
            dut->lead = t + 1 < cfg.dim_p;
            dut.settle();
            for (int r = 0; r < N && k_base + r < cfg.dim_k; ++r) {
                const int p = r == 0 ? t + 1 : t;
                if (p < 0 || p >= cfg.dim_p) continue;  // 這個週期這一列不讀
                const int k = k_base + r, ic = k % a.c, fx = k / a.c % a.fw, fy = k / a.c / a.fw;  // 規格第 3 節
                const int iy = p / g.ow * a.stride_h - g.pad_top + fy, ix = p % g.ow * a.stride_w - g.pad_left + fx;
                const bool in = iy >= 0 && iy < a.h && ix >= 0 && ix < a.w;
                if (!in && outside) ++*outside;
                const int want = (iy * a.w + ix) * a.c + ic;
                if (dut->in_image[u(r)] == in && (!in || dut->addr[u(r)] == want)) continue;
                const auto say = [](bool inside, int at) { return inside ? "位址 " + std::to_string(at) : std::string("圖外"); };
                ADD_FAILURE() << "第一個不同：第 " << p << " 個位置、第 " << k << " 個輸入 (iy, ix, ic) = (" << iy << ", " << ix
                              << ", " << ic << ")：RTL " << say(dut->in_image[u(r)], dut->addr[u(r)]) << "，照定義 "
                              << say(in, want) << "\n  輸入 " << a.h << "×" << a.w << "×" << a.c << "、濾波器 " << a.fh << "×"
                              << a.fw << "、stride " << a.stride_h << "×" << a.stride_w;
                return false;
            }
            dut.tick();
        }
        dut->lead = 0;
    }
    return true;
}

void reset(ClockedDut<Vaddr_gen>& dut) {
    dut->rst_n = 0;
    dut.tick();
    dut->rst_n = 1;
}

// 3×3 same、stride 2、輸入 8×8：上、左補 0 格，下、右補 1 格（不對稱）。
TEST(AddrGen, AsymmetricPadding) {
    const Geometry a{8, 8, 3, 3, 3, 2, 2, npu::Padding::Same};
    ASSERT_EQ(layer(a).pad_top, 0);
    ClockedDut<Vaddr_gen> dut("addr_gen_Asymmetric");
    reset(dut);
    int outside = 0;
    EXPECT_TRUE(matches(dut, a, &outside));
    EXPECT_EQ(outside, (4 * 3 + 4 * 3 - 1) * 3) << "4×4 個窗口，下面一排、右邊一行各碰到圖外";
}

// 教學書第 24 章的例子：輸入 5×5×1、3×3 same、stride 2，9 個窗口。錄波形的示範用它。
TEST(AddrGen, SmallExample) {
    ClockedDut<Vaddr_gen> dut("addr_gen_SmallExample");
    reset(dut);
    int outside = 0;
    EXPECT_TRUE(matches(dut, {5, 5, 1, 3, 3, 2, 2, npu::Padding::Same}, &outside));
    EXPECT_EQ(outside, 9 * 9 - 7 * 7) << "每個方向的 9 格裡有 2 格在圖外";
}

TEST(AddrGen, RandomShapes) {
    ClockedDut<Vaddr_gen> dut("addr_gen_Random");
    reset(dut);
    std::mt19937_64 rng(24);
    const auto in = [&](int lo, int hi) { return lo + static_cast<int>(rng() % static_cast<uint64_t>(hi - lo + 1)); };
    int outside = 0;
    for (int i = 0; i < 1000; ++i) {
        Geometry a{in(1, 14), in(1, 14), in(1, 9), in(1, 6), in(1, 6), in(1, 4), in(1, 4),
                   in(0, 1) ? npu::Padding::Same : npu::Padding::Valid};
        if (i % 50 == 0) a.stride_h = a.stride_w = 1 << 20;  // 比圖大很多：只有一格輸出
        if (a.padding == npu::Padding::Valid) {
            a.fh = std::min(a.fh, a.h);
            a.fw = std::min(a.fw, a.w);
        }
        ASSERT_TRUE(matches(dut, a, &outside)) << "第 " << i << " 組";
    }
    EXPECT_GT(outside, 10000);  // 圖外的點真的有走到
}
}  // namespace
