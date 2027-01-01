// rtl/npu_core.sv：conv2d、depthwise、全連接。放得進緩衝區的每一層，累加值與輸出都和功能模型相同，
// 計算週期等於規格 4.2 的公式，容差 0。總週期與搬運在 test_npu_core.cpp。
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <vector>

#include "../conv_vectors.h"
#include "bitexact/npu/conv.h"
#include "bitexact/npu/layers.h"
#include "bitexact/npu/mac_array.h"
#include "bitexact/npu/model.h"
#include "bitexact/npu/tiling.h"
#include "layer_dut.h"

namespace {
namespace npu = bitexact::npu;
using bitexact::rtl_test::LayerDut;
using bitexact::rtl_test::LayerRun;
using npu::LayerType;
using npu::Shape;
using npu::Tensor;

uint64_t gemm_cycles(int P, int K, int M) {  // 規格 4.2 的 G，N = 8，另外寫一次
    const int tk = (K + 7) / 8, tm = (M + 7) / 8;
    return static_cast<uint64_t>(tm * (tk * (3 * 8 + P - 2) + P + 6));
}
uint64_t compute_cycles(const npu::LayerGeometry& g) {
    const int P = g.oh * g.ow;
    // 第一個值從 SRAM 讀出來要等 2 個週期，一層等一次。
    if (g.type == LayerType::Depthwise) return 2 + static_cast<uint64_t>(g.cin) * gemm_cycles(P, g.fh * g.fw, g.mult);
    return 2 + gemm_cycles(P, g.fh * g.fw * g.cin, g.cout);
}

// 跑幾組、放不進緩衝區而略過幾組：測試結束時印出來，不默默略過。
struct Count {
    int run = 0, skipped = 0;
    void print(const char* what) const { std::cout << what << "：跑 " << run << " 組、放不進緩衝區略過 " << skipped << " 組\n"; }
};

bool fits(const npu::LayerGeometry& g) {
    try {
        return npu::plan_tiles(g, npu::NpuConfig{}).tiles.size() == 1;
    } catch (const npu::NpuError&) {
        return false;
    }
}

std::string where(const Shape& s, size_t i) {
    const auto c = static_cast<size_t>(s.c), w = static_cast<size_t>(s.w);
    return "(y=" + std::to_string(i / (c * w)) + ", x=" + std::to_string(i / c % w) + ", c=" + std::to_string(i % c) + ")";
}

// 一筆層紀錄：標頭在這裡用不到（設定由 C++ 換算），放垃圾值；後面接參數與權重。
std::vector<uint8_t> record(const npu::Layer& L, const npu::LayerConfig& cfg) {
    std::vector<uint8_t> bytes(static_cast<size_t>(cfg.header_bytes), 0xEE);
    const std::vector<uint8_t> params = npu::weight_buffer(L);
    bytes.insert(bytes.end(), params.begin(), params.end());
    return bytes;
}

// 一張輸入的一層：和答案（累加值、輸出）比，也比週期數。相同回傳 true。
bool matches(LayerDut& dut, const npu::Layer& L, const Tensor<int8_t>& input, const Shape& os, const int32_t* acc, const int8_t* out) {
    const npu::LayerGeometry g = npu::layer_geometry(L, input);
    const uint64_t cycles = compute_cycles(g);
    const npu::LayerConfig cfg = npu::layer_config(L, g);
    const LayerRun r = dut.run(cfg, record(L, cfg), input.data(), cycles + 5000);
    const std::string shape = "\n  " + std::string(npu::layer_name(L.type)) + "：輸入 " + std::to_string(g.h) + "×" +
                              std::to_string(g.w) + "×" + std::to_string(g.cin) + "、濾波器 " + std::to_string(g.fh) + "×" +
                              std::to_string(g.fw) + "、輸出 " + std::to_string(os.h) + "×" + std::to_string(os.w) + "×" +
                              std::to_string(os.c) + "、輸入 zero point " + std::to_string(L.conv.input_zero_point);
    for (size_t i = 0; i < os.elements(); ++i) {
        if (r.writes[i] == 1 && r.acc[i] == acc[i] && r.out[i] == out[i]) continue;
        ADD_FAILURE() << "第一個不同：輸出座標 " << where(os, i) << "：累加值 RTL " << r.acc[i] << "，模型 " << acc[i]
                      << "；int8 RTL " << int{r.out[i]} << "，模型 " << int{out[i]} << "；寫了 " << r.writes[i] << " 次" << shape;
        return false;
    }
    if (r.compute != cycles || r.overflow || r.stray || !LayerDut::clean(r)) {
        ADD_FAILURE() << "第一個不同：計算週期 RTL " << r.compute << "，公式 " << cycles << "；overflow = " << r.overflow
                      << "；寫到輸出範圍以外 " << r.stray << " 次；做完了嗎 " << r.finished << "；外部記憶體：" << r.memory_error
                      << (r.guard == std::vector<uint8_t>(8, 0xCC) ? "" : "（寫超過輸出區的結尾）") << shape;
        return false;
    }
    return true;
}

npu::Layer make_layer(LayerType type, const Tensor<int8_t>& weights, const std::vector<int32_t>& bias, const npu::ConvParams& p) {
    npu::Layer L;
    L.type = type;
    L.weights = weights;
    L.bias = bias;
    L.conv = p;
    return L;
}

// ---- Phase 3 的向量：NumPy 算的答案 ----
void check_vectors(const char* name, const char* magic, bool depthwise) {
    LayerDut dut(std::string("layer_") + name);
    Count count;
    const auto check = [&](uint32_t k, const bitexact::test::ConvCase& c) {
        if (testing::Test::HasFailure()) return;
        const npu::Layer L = make_layer(depthwise ? LayerType::Depthwise : LayerType::Conv2d, c.weights, c.bias, c.p);
        const Shape os{1, c.out_shape.h, c.out_shape.w, c.out_shape.c};
        const Shape is{1, c.input.shape().h, c.input.shape().w, c.input.shape().c};
        for (int n = 0; n < c.input.shape().n; ++n) {  // NPU 一次一張
            Tensor<int8_t> one(is);
            const auto from = c.input.data().begin() + static_cast<std::ptrdiff_t>(is.elements()) * n;
            std::copy_n(from, is.elements(), one.data().begin());
            if (!fits(npu::layer_geometry(L, one))) {
                ++count.skipped;
                continue;
            }
            const size_t at = os.elements() * static_cast<size_t>(n);
            if (!matches(dut, L, one, os, &c.acc[at], &c.out[at])) ADD_FAILURE() << name << " 第 " << k << " 組、第 " << n << " 張";
            ++count.run;
        }
    };
    ASSERT_NO_THROW(bitexact::test::for_each_conv_case(name, magic, depthwise, check));
    count.print(name);
}
TEST(LayerCompute, Conv2dVectors) { check_vectors("conv.bin", "BXCV", false); }
TEST(LayerCompute, DepthwiseVectors) { check_vectors("dwconv.bin", "BXDW", true); }

// ---- 向量的形狀都很小；這裡用大的，把緩衝區用滿，也讓通道數超過 N ----
class Random {
  public:
    explicit Random(uint64_t seed) : rng_(seed) {}
    int in(int lo, int hi) { return lo + static_cast<int>(rng_() % static_cast<uint64_t>(hi - lo + 1)); }
    Tensor<int8_t> tensor(Shape s, int lo) {
        Tensor<int8_t> t(s);
        for (auto& v : t.data()) v = static_cast<int8_t>(in(lo, 127));
        return t;
    }
    npu::ConvParams params(int cout) {
        npu::ConvParams p;
        for (int c = 0; c < cout; ++c) {
            p.output_multiplier.push_back(in(1 << 30, std::numeric_limits<int32_t>::max()));
            p.output_shift.push_back(in(-14, -6));
        }
        p.input_zero_point = in(-128, 127);
        p.output_zero_point = in(-30, 30);
        return p;
    }
    std::vector<int32_t> bias(int cout) {
        std::vector<int32_t> b;
        for (int c = 0; c < cout; ++c) b.push_back(in(-20000, 20000));
        return b;
    }

  private:
    std::mt19937_64 rng_;
};

TEST(LayerCompute, LargeLayers) {
    LayerDut dut("layer_Large");
    Random rnd(2024);
    Count count;
    while (count.run < 150) {
        const bool dw = count.run % 2;
        const Shape is{1, rnd.in(1, 24), rnd.in(1, 24), rnd.in(1, 40)};
        const int mult = dw ? rnd.in(1, 10) : 1, cout = dw ? is.c * mult : rnd.in(1, 60), fh = rnd.in(1, 5), fw = rnd.in(1, 5);
        npu::ConvParams p = rnd.params(cout);
        p.stride_h = rnd.in(1, 3);
        p.stride_w = rnd.in(1, 3);
        p.padding = npu::Padding::Same;
        p.depth_multiplier = mult;
        const npu::Layer L = make_layer(dw ? LayerType::Depthwise : LayerType::Conv2d,
                                        rnd.tensor(dw ? Shape{1, fh, fw, cout} : Shape{cout, fh, fw, is.c}, -127), rnd.bias(cout), p);
        const Tensor<int8_t> input = rnd.tensor(is, -128);
        if (!fits(npu::layer_geometry(L, input))) {
            ++count.skipped;
            continue;
        }
        Tensor<int32_t> acc(Shape{});
        const Tensor<int8_t> out = dw ? npu::depthwise_conv2d(input, L.weights, L.bias, p, &acc) : npu::conv2d(input, L.weights, L.bias, p, &acc);
        ASSERT_TRUE(matches(dut, L, input, out.shape(), acc.data().data(), out.data().data())) << "第 " << count.run << " 組";
        ++count.run;
    }
    count.print("大的形狀");
}

TEST(LayerCompute, FullyConnected) {
    LayerDut dut("layer_FullyConnected");
    Random rnd(7);
    for (int i = 0; i < 100; ++i) {
        const Shape is = i == 0 ? Shape{1, 1, 1, 8180} : Shape{1, rnd.in(1, 5), rnd.in(1, 5), rnd.in(1, 16)};  // 第 0 組：K 的上限
        const int K = static_cast<int>(is.elements()), cout = i == 0 ? 1 : rnd.in(1, std::min(64, 8192 / (K + 12)));
        const npu::Layer L = make_layer(LayerType::FullyConnected, rnd.tensor(Shape{cout, 1, 1, K}, -127), rnd.bias(cout), rnd.params(cout));
        const Tensor<int8_t> input = rnd.tensor(is, -128);
        ASSERT_TRUE(fits(npu::layer_geometry(L, input)));
        Tensor<int32_t> acc(Shape{});
        const Tensor<int8_t> out = npu::fully_connected(input, L.weights, L.bias, L.conv, &acc);
        ASSERT_TRUE(matches(dut, L, input, out.shape(), acc.data().data(), out.data().data())) << "第 " << i << " 組";
    }
}

// 小 CNN 的第 0、2、4、6 層：計算週期是規格 9.1 的表。
TEST(LayerCompute, TinyCnn) {
    const auto model = npu::Model::load(std::string(BITEXACT_MODEL_DIR) + "/tiny_cnn.bin");
    const auto images = npu::load_test_images(std::string(BITEXACT_MODEL_DIR) + "/test_inputs.bin");
    LayerDut dut("layer_TinyCnn");
    const uint64_t want[7] = {244, 0, 786, 0, 122, 0, 384};
    for (size_t n = 0; n < 5; ++n) {
        Tensor<int8_t> input = images.images[n];
        const auto golden = model.run(input);
        for (size_t l = 0; l < golden.size(); ++l) {
            if (golden[l].acc) {
                const npu::Layer& L = model.layers()[l];
                EXPECT_EQ(compute_cycles(npu::layer_geometry(L, input)), want[l]);
                const Tensor<int8_t>& out = golden[l].out;
                ASSERT_TRUE(matches(dut, L, input, out.shape(), golden[l].acc->data().data(), out.data().data()))
                    << "影像 " << n << "、第 " << l << " 層";
            }
            input = golden[l].out;
        }
    }
}

// 溢位：任何一個輸出通道、任何一次矩陣乘法超出 int32，這一層結束時 overflow = 1；下一層從 0 開始。
TEST(LayerCompute, OverflowIsPerLayer) {
    LayerDut dut("layer_Overflow");
    const Tensor<int8_t> input(Shape{1, 1, 1, 3});  // 全部是 0；zero point −1，減掉之後是 1
    Tensor<int8_t> w(Shape{1, 1, 1, 3});
    std::fill(w.data().begin(), w.data().end(), int8_t{1});
    npu::ConvParams p;
    p.input_zero_point = -1;
    p.output_multiplier.assign(3, 1 << 30);
    p.output_shift.assign(3, 0);
    const auto overflow = [&](std::vector<int32_t> bias) {
        const npu::Layer L = make_layer(LayerType::Depthwise, w, bias, p);
        const npu::LayerConfig cfg = npu::layer_config(L, npu::layer_geometry(L, input));
        return dut.run(cfg, record(L, cfg), input.data(), 1000).overflow;
    };
    constexpr int32_t kMax = std::numeric_limits<int32_t>::max();
    EXPECT_FALSE(overflow({0, kMax - 1, 0})) << "剛好 2^31 − 1";
    EXPECT_TRUE(overflow({kMax, 0, 0})) << "第 0 次矩陣乘法超出，後面兩次沒有";
    EXPECT_FALSE(overflow({0, 0, 0})) << "上一層的溢位不能留到這一層";
}
}  // namespace
