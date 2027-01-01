// NPU 的架構模型（Step 15）：時序照 docs/npu-spec.md 第 4 節，週期數等於規格的公式，結果等於功能模型。
#include "bitexact/npu/mac_array.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "bitexact/npu/regs.h"

namespace npu = bitexact::npu;
using npu::ArrayEvent;
using npu::MacArray;
using npu::Shape;
using npu::Tensor;

namespace {

// 規格 4.2 的公式，在測試裡另外寫一次：模型是照時序「數」出來的，兩者要完全相同。
uint64_t G(int n, int P, int K, int M) {
    const uint64_t tk = static_cast<uint64_t>((K + n - 1) / n), tm = static_cast<uint64_t>((M + n - 1) / n);
    return tm * (tk * static_cast<uint64_t>(3 * n + P - 2) + static_cast<uint64_t>(P + 6));
}

std::vector<int64_t> naive(int P, int K, int M, const std::vector<int32_t>& X, const std::vector<int8_t>& W,
                           const std::vector<int64_t>& init) {
    std::vector<int64_t> y = init;
    for (int p = 0; p < P; ++p)
        for (int m = 0; m < M; ++m)
            for (int k = 0; k < K; ++k)
                y[static_cast<size_t>(p * M + m)] += int64_t{X[static_cast<size_t>(p * K + k)]} * W[static_cast<size_t>(k * M + m)];
    return y;
}

// 規格 4.3 的例子 A：N = 2、P = 3、K = 2、M = 2。
const std::vector<int32_t> kXa = {1, 2, 3, 4, 5, 6};
const std::vector<int8_t> kWa = {1, -1, 2, 1};

TEST(MacArray, ExampleAFollowsTheSpecTable) {
    std::vector<ArrayEvent> ev;
    std::vector<int64_t> acc(6, 0);
    const uint64_t cycles = MacArray(2).gemm(3, 2, 2, kXa, kWa, acc, [&](const ArrayEvent& e) { ev.push_back(e); });
    EXPECT_EQ(cycles, 16u);
    EXPECT_EQ(acc, (std::vector<int64_t>{5, 1, 11, 1, 17, 1}));

    using T = std::tuple<int, uint64_t, int, int, int>;  // 種類、週期、列、行、p
    std::set<T> got;
    for (const auto& e : ev) got.insert({e.kind, e.cycle, e.row, e.col, e.p});
    // 規格 4.3 的表，逐列抄過來。
    const std::set<T> want = {
        {ArrayEvent::LoadRow, 0, 0, -1, -1}, {ArrayEvent::LoadRow, 1, 1, -1, -1},
        {ArrayEvent::Mac, 2, 0, 0, 0},
        {ArrayEvent::Mac, 3, 0, 1, 0}, {ArrayEvent::Mac, 3, 1, 0, 0}, {ArrayEvent::Mac, 3, 0, 0, 1},
        {ArrayEvent::Output, 3, -1, 0, 0},
        {ArrayEvent::Mac, 4, 1, 1, 0}, {ArrayEvent::Mac, 4, 0, 1, 1}, {ArrayEvent::Mac, 4, 1, 0, 1},
        {ArrayEvent::Mac, 4, 0, 0, 2}, {ArrayEvent::Output, 4, -1, 1, 0}, {ArrayEvent::Output, 4, -1, 0, 1},
        {ArrayEvent::Mac, 5, 1, 1, 1}, {ArrayEvent::Mac, 5, 0, 1, 2}, {ArrayEvent::Mac, 5, 1, 0, 2},
        {ArrayEvent::Output, 5, -1, 1, 1}, {ArrayEvent::Output, 5, -1, 0, 2},
        {ArrayEvent::Mac, 6, 1, 1, 2}, {ArrayEvent::Output, 6, -1, 1, 2},
        {ArrayEvent::Requant, 7, -1, -1, 0}, {ArrayEvent::Requant, 8, -1, -1, 1}, {ArrayEvent::Requant, 9, -1, -1, 2},
        {ArrayEvent::Write, 13, -1, -1, 0}, {ArrayEvent::Write, 14, -1, -1, 1}, {ArrayEvent::Write, 15, -1, -1, 2},
    };
    EXPECT_EQ(got, want);
    EXPECT_EQ(ev.size(), want.size()) << "同一件事記了兩次";
    // 部分和的值（Step 22）：手算。第 0 列是 x[0]·w[0][c]；第 1 列再加 x[1]·w[1][c]，就是 Y。離開陣列的值等於最下面一列。
    const int64_t row0[3][2] = {{1, -1}, {3, -3}, {5, -5}}, y[3][2] = {{5, 1}, {11, 1}, {17, 1}};
    for (const auto& e : ev) {
        if (e.kind != ArrayEvent::Mac && e.kind != ArrayEvent::Output) continue;
        const bool first_row = e.kind == ArrayEvent::Mac && e.row == 0;
        EXPECT_EQ(e.psum, (first_row ? row0 : y)[e.p][e.col]) << "PE(" << e.row << ", " << e.col << ")，p = " << e.p;
    }
}

TEST(MacArray, ExampleBPadsRowsAndColumnsWithZeros) {
    // 規格 4.4：N = 2、P = 2、K = 3、M = 3 → 40 週期；補 0 的列與行照樣花週期。
    const std::vector<int32_t> X = {1, -2, 3, 4, 5, -6};
    const std::vector<int8_t> W = {1, 2, 3, -4, 5, -6, 7, 8, -9};
    std::vector<int64_t> acc = {10, 20, 30, 40, 50, 60};  // bias 當初值
    const auto want = naive(2, 3, 3, X, W, acc);
    int outputs = 0;
    EXPECT_EQ(MacArray(2).gemm(2, 3, 3, X, W, acc,
                               [&](const ArrayEvent& e) { outputs += e.kind == ArrayEvent::Output; }),
              40u);
    EXPECT_EQ(acc, want);
    // 第二塊的第 1 行是補的（m = 3 ≥ M）：照樣花週期，但沒有結果離開陣列。
    // 每一塊 K 都交出一次部分和：P × M × T_k = 2 × 3 × 2 = 12 個（補的行也算就會是 16）。
    EXPECT_EQ(outputs, 12);
}

TEST(MacArray, CyclesEqualTheFormulaAndValuesEqualAMatrixProduct) {
    uint32_t s = 12345;
    auto rnd = [&](int lo, int hi) {
        s = s * 1103515245u + 12345u;
        return lo + static_cast<int>((s >> 8) % static_cast<uint32_t>(hi - lo + 1));
    };
    for (int t = 0; t < 300; ++t) {
        const int n = rnd(1, 8), P = rnd(1, 20), K = rnd(1, 20), M = rnd(1, 20);
        std::vector<int32_t> X(static_cast<size_t>(P * K));
        std::vector<int8_t> W(static_cast<size_t>(K * M));
        std::vector<int64_t> acc(static_cast<size_t>(P * M));
        for (auto& v : X) v = rnd(-255, 255);
        for (auto& v : W) v = static_cast<int8_t>(rnd(-127, 127));
        for (auto& v : acc) v = rnd(-1000, 1000);
        const auto want = naive(P, K, M, X, W, acc);
        ASSERT_EQ(MacArray(n).gemm(P, K, M, X, W, acc), G(n, P, K, M)) << "N " << n << " P " << P << " K " << K << " M " << M;
        ASSERT_EQ(acc, want) << "N " << n << " P " << P << " K " << K << " M " << M;
    }
}

// 小的隨機層：每一種都和功能模型逐位元相同，計算週期照規格的公式。
TEST(CycleLayers, MatchTheFunctionalModel) {
    uint32_t s = 777;
    auto rnd = [&](int lo, int hi) {
        s = s * 1103515245u + 12345u;
        return lo + static_cast<int>((s >> 8) % static_cast<uint32_t>(hi - lo + 1));
    };
    auto fill = [&](Tensor<int8_t>& t, int lo, int hi) {
        for (auto& v : t.data()) v = static_cast<int8_t>(rnd(lo, hi));
    };
    for (int t = 0; t < 40; ++t) {
        npu::NpuConfig cfg;
        cfg.n = rnd(1, 4);
        const int h = rnd(1, 6), w = rnd(1, 6), c = rnd(1, 5), cout = rnd(1, 6), fh = rnd(1, 3), fw = rnd(1, 3);
        Tensor<int8_t> in(Shape{1, h, w, c});
        fill(in, -128, 127);
        npu::ConvParams p;
        p.stride_h = rnd(1, 2);
        p.stride_w = rnd(1, 2);
        p.padding = rnd(0, 1) ? npu::Padding::Same : npu::Padding::Valid;
        p.input_zero_point = rnd(-128, 127);
        p.output_zero_point = rnd(-128, 127);
        p.act_min = rnd(-128, 0);
        p.act_max = rnd(0, 127);
        if (npu::conv_output_size(h, fh, p.stride_h, p.padding) < 1 ||
            npu::conv_output_size(w, fw, p.stride_w, p.padding) < 1)
            continue;
        const int oh = npu::conv_output_size(h, fh, p.stride_h, p.padding);
        const int ow = npu::conv_output_size(w, fw, p.stride_w, p.padding);
        const int P = oh * ow;
        auto per_channel = [&](int n_out) {
            p.output_multiplier.assign(static_cast<size_t>(n_out), 0);
            p.output_shift.assign(static_cast<size_t>(n_out), 0);
            std::vector<int32_t> bias(static_cast<size_t>(n_out));
            for (int k = 0; k < n_out; ++k) {
                p.output_multiplier[static_cast<size_t>(k)] = rnd(1 << 30, 0x7fffffff);
                p.output_shift[static_cast<size_t>(k)] = rnd(-12, -4);
                bias[static_cast<size_t>(k)] = rnd(-5000, 5000);
            }
            return bias;
        };
        {  // conv2d
            Tensor<int8_t> f(Shape{cout, fh, fw, c});
            fill(f, -127, 127);
            const auto bias = per_channel(cout);
            Tensor<int32_t> a1(Shape{1, 1, 1, 1}), a2(Shape{1, 1, 1, 1});
            npu::LayerStats st;
            const auto want = npu::conv2d(in, f, bias, p, &a1);
            const auto got = npu::cycle_conv2d(in, f, bias, p, cfg, &st, &a2);
            ASSERT_EQ(got.data(), want.data()) << "conv2d 第 " << t << " 組";
            ASSERT_EQ(a2.data(), a1.data());
            EXPECT_EQ(st.compute_cycles, 2 + G(cfg.n, P, fh * fw * c, cout));
            EXPECT_EQ(st.useful_macs, static_cast<uint64_t>(P * fh * fw * c * cout));
        }
        {  // depthwise
            p.depth_multiplier = rnd(1, 2);
            Tensor<int8_t> f(Shape{1, fh, fw, c * p.depth_multiplier});
            fill(f, -127, 127);
            const auto bias = per_channel(c * p.depth_multiplier);
            npu::LayerStats st;
            const auto want = npu::depthwise_conv2d(in, f, bias, p);
            const auto got = npu::cycle_depthwise_conv2d(in, f, bias, p, cfg, &st);
            ASSERT_EQ(got.data(), want.data()) << "depthwise 第 " << t << " 組";
            EXPECT_EQ(st.compute_cycles, 2 + static_cast<uint64_t>(c) * G(cfg.n, P, fh * fw, p.depth_multiplier));
            p.depth_multiplier = 1;
        }
        {  // fully_connected
            const int k = h * w * c;
            Tensor<int8_t> f(Shape{cout, 1, 1, k});
            fill(f, -127, 127);
            const auto bias = per_channel(cout);
            npu::LayerStats st;
            const auto want = npu::fully_connected(in, f, bias, p);
            const auto got = npu::cycle_fully_connected(in, f, bias, p, cfg, &st);
            ASSERT_EQ(got.data(), want.data()) << "fully_connected 第 " << t << " 組";
            EXPECT_EQ(st.compute_cycles, 2 + G(cfg.n, 1, k, cout));
        }
        {  // 池化與 relu（PPU）
            npu::PoolParams pp{fh, fw, p.stride_h, p.stride_w, p.padding, p.act_min, p.act_max};
            const uint64_t groups = static_cast<uint64_t>((c + cfg.n - 1) / cfg.n);
            npu::LayerStats s1, s2, s3;
            ASSERT_EQ(npu::cycle_max_pool(in, pp, cfg, &s1).data(), npu::max_pool(in, pp).data()) << "max_pool 第 " << t << " 組";
            ASSERT_EQ(npu::cycle_avg_pool(in, pp, cfg, &s2).data(), npu::avg_pool(in, pp).data()) << "avg_pool 第 " << t << " 組";
            ASSERT_EQ(npu::cycle_relu(in, p.input_zero_point, cfg, &s3).data(), npu::relu(in, p.input_zero_point).data());
            const uint64_t pool_cycles = static_cast<uint64_t>(P * fh * fw) * groups;
            EXPECT_EQ(s1.compute_cycles, pool_cycles + 2) << "給了最後一格的位址，2 個週期之後才寫";
            EXPECT_EQ(s2.compute_cycles, pool_cycles + 8 * static_cast<uint64_t>(P) * groups + 2) << "平均：每個窗口多 8 個週期除法";
            EXPECT_EQ(s3.compute_cycles, static_cast<uint64_t>(h * w) * groups + 2);
        }
    }
}

TEST(CycleLayers, SameErrorsAsTheFunctionalModel) {
    npu::NpuConfig cfg;
    Tensor<int8_t> in(Shape{1, 2, 2, 1});
    in.data() = {127, 127, 127, 127};
    Tensor<int8_t> f(Shape{1, 2, 2, 1});
    f.data() = {127, 127, 127, 127};
    npu::ConvParams p;
    p.input_zero_point = -128;
    p.output_multiplier = {1 << 30};
    p.output_shift = {0};
    const std::vector<int32_t> big = {2147483647 - 1000};  // 累加器 = bias + 4 × 127 × 255 → 超出 int32
    EXPECT_THROW(npu::conv2d(in, f, big, p), std::overflow_error);
    EXPECT_THROW(npu::cycle_conv2d(in, f, big, p, cfg), std::overflow_error);
    f.data()[0] = -128;  // 規格 7.1：權重不能是 -128
    EXPECT_THROW(npu::cycle_conv2d(in, f, {0}, p, cfg), std::invalid_argument);
}

// 規格 9.1 的表：入庫的小 CNN，N = 8，一張影像。
TEST(CycleModel, TinyCnnMatchesTheSpecTable) {
    const auto model = npu::Model::load(std::string(BITEXACT_MODEL_DIR) + "/tiny_cnn.bin");
    const auto images = npu::load_test_images(std::string(BITEXACT_MODEL_DIR) + "/test_inputs.bin");
    std::vector<npu::LayerStats> st;
    const auto got = npu::run_model_cycle(model, images.images[0], npu::NpuConfig{}, &st);
    const auto want = model.run(images.images[0]);
    ASSERT_EQ(got.size(), 7u);
    ASSERT_EQ(st.size(), 7u);
    for (size_t i = 0; i < 7; ++i) {
        EXPECT_EQ(got[i].out.data(), want[i].out.data()) << "第 " << i << " 層";
        ASSERT_EQ(got[i].acc.has_value(), want[i].acc.has_value()) << "第 " << i << " 層";
        if (want[i].acc) {
            EXPECT_EQ(got[i].acc->data(), want[i].acc->data()) << "第 " << i << " 層";
        }
    }
    const uint64_t compute[7] = {244, 66, 786, 18, 122, 98, 384};
    const uint64_t total[7] = {396, 203, 898, 103, 269, 195, 545};
    const uint64_t bytes[7] = {220 + 64 + 512, 36 + 512 + 128, 220 + 128 + 128, 8 + 128 + 128,
                               372 + 128 + 256, 36 + 256 + 64, 792 + 64 + 10};
    uint64_t sum = 0;
    for (size_t i = 0; i < 7; ++i) {
        EXPECT_EQ(st[i].compute_cycles, compute[i]) << "第 " << i << " 層";
        EXPECT_EQ(st[i].total_cycles, total[i]) << "第 " << i << " 層";
        EXPECT_EQ(st[i].ext_bytes, bytes[i]) << "第 " << i << " 層";
        sum += st[i].total_cycles;
    }
    EXPECT_EQ(sum, 2609u);
}

TEST(CycleModel, LayersThatDoNotFitAreRejected) {
    const auto model = npu::Model::load(std::string(BITEXACT_MODEL_DIR) + "/tiny_cnn.bin");
    const auto images = npu::load_test_images(std::string(BITEXACT_MODEL_DIR) + "/test_inputs.bin");
    npu::NpuConfig small;
    small.obuf = 4;  // Step 16 起放不下會切塊；連 1 列 × 1 個通道（8 位元組）都放不下才拒收
    try {
        npu::run_model_cycle(model, images.images[0], small);
        FAIL() << "沒有拒收";
    } catch (const npu::NpuError& e) {
        EXPECT_EQ(e.code, NPU_ERR_TOO_LARGE);
        EXPECT_NE(std::string(e.what()).find("第 0 層"), std::string::npos) << e.what();
    }
    npu::NpuConfig rows;
    rows.acc_rows = 4;  // 第 0 層 1 列就有 8 個輸出位置 > 4
    EXPECT_THROW(npu::run_model_cycle(model, images.images[0], rows), npu::NpuError);
}

// 規格 7.2：形狀與參數（ERR_SHAPE，第 4 步）先於放不放得進（ERR_TOO_LARGE，第 5 步）。
TEST(CycleModel, ShapeErrorsComeBeforeTooLarge) {
    const auto model = npu::Model::load(std::string(BITEXACT_MODEL_DIR) + "/tiny_cnn.bin");
    npu::NpuConfig small;
    small.obuf = 4;                         // 第 0 層連 1 列都放不下……
    const Tensor<int8_t> wrong(Shape{1, 8, 8, 3});  // ……輸入通道也和權重接不上
    EXPECT_THROW(npu::check_fits(model.layers()[0], wrong, small), std::invalid_argument);
    const Tensor<int8_t> right(Shape{1, 8, 8, 1});
    EXPECT_THROW(npu::check_fits(model.layers()[0], right, small), npu::NpuError);
}

}  // namespace
