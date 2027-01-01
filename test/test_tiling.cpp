// 切塊、緩衝區與 DMA（Step 16）：塊的大小照 docs/npu-spec.md 第 8.2 節選，切塊後的結果和不切相同（等於功能模型），
// 週期與流量等於第 9 節的公式。公式在這裡另外寫一次，不呼叫模型的程式。
#include "bitexact/npu/tiling.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/dma.h"
#include "bitexact/npu/layers.h"
#include "bitexact/npu/mac_array.h"
#include "bitexact/npu/model.h"
#include "bitexact/npu/regs.h"

namespace npu = bitexact::npu;
using npu::LayerType;
using npu::Shape;
using npu::Tensor;

namespace {

uint64_t G(int n, int P, int K, int M) {
    const uint64_t tk = static_cast<uint64_t>((K + n - 1) / n), tm = static_cast<uint64_t>((M + n - 1) / n);
    return tm * (tk * static_cast<uint64_t>(3 * n + P - 2) + static_cast<uint64_t>(P + 6));
}
uint64_t dma(uint64_t n) { return 16 + (n + 7) / 8; }
uint64_t ceil_div(uint64_t a, uint64_t b) { return (a + b - 1) / b; }

// 測試這邊的一層：形狀與參數（規格第 8 節要的那些）。
struct Geo {
    LayerType type;
    int h, w, cin, oh, ow, cout, fh = 1, fw = 1, sh = 1, pt = 0, mult = 1;
    bool mac() const { return type == LayerType::Conv2d || type == LayerType::Depthwise || type == LayerType::FullyConnected; }
    uint64_t hdr() const {
        switch (type) {
            case LayerType::Conv2d:
            case LayerType::Depthwise: return 44;
            case LayerType::FullyConnected: return 24;
            case LayerType::MaxPool:
            case LayerType::AvgPool: return 28;
            case LayerType::Relu: return 0;
        }
        return 0;
    }
    // 一組 c 個輸出通道的參數（規格第 9 節）：12 × c + 權重。
    uint64_t params(int c) const {
        switch (type) {
            case LayerType::Conv2d: return static_cast<uint64_t>(c) * static_cast<uint64_t>(fh * fw * cin + 12);
            case LayerType::Depthwise: return static_cast<uint64_t>(c) * static_cast<uint64_t>(fh * fw + 12);
            case LayerType::FullyConnected: return static_cast<uint64_t>(c) * static_cast<uint64_t>(cin + 12);
            default: return 0;
        }
    }
    int cin_of(int c) const {
        if (type == LayerType::Conv2d || type == LayerType::FullyConnected) return cin;
        if (type == LayerType::Depthwise) return c / mult;
        return c;
    }
    int rin(int r) const { return std::min(h, (r - 1) * sh + fh); }  // 規格 8.1 的 halo
    // 規格 8.1 的表：c 個通道、r 列放得進嗎？
    bool fits(int c, int r, const npu::NpuConfig& cfg) const {
        if (params(c) > cfg.wbuf) return false;
        if (static_cast<uint64_t>(rin(r)) * static_cast<uint64_t>(w) * static_cast<uint64_t>(cin_of(c)) > cfg.ibuf) return false;
        if (static_cast<uint64_t>(r) * static_cast<uint64_t>(ow) * static_cast<uint64_t>(c) > cfg.obuf) return false;
        if (mac() && r * ow > cfg.acc_rows) return false;
        return true;
    }
    uint64_t compute(int c, int rows, int n) const {
        const int P = rows * ow;
        switch (type) {
            case LayerType::Conv2d: return G(n, P, fh * fw * cin, c);
            case LayerType::Depthwise: return static_cast<uint64_t>(c / mult) * G(n, P, fh * fw, mult);
            case LayerType::FullyConnected: return G(n, 1, cin, c);
            case LayerType::MaxPool:
            case LayerType::AvgPool:  // 平均的每個窗口多 8 個週期除法
                return static_cast<uint64_t>(P * (fh * fw + (type == LayerType::AvgPool ? 8 : 0))) * ceil_div(static_cast<uint64_t>(c), static_cast<uint64_t>(n));
            case LayerType::Relu: return static_cast<uint64_t>(rows * w) * ceil_div(static_cast<uint64_t>(c), static_cast<uint64_t>(n));
        }
        return 0;
    }
};

struct Expect {
    uint64_t total = 0, compute = 0, transfer = 0, wait = 0, bytes = 0, tiles = 0;
};

// 規格第 8.3、9 節：照搬運的順序加總。
Expect expect(const Geo& g, int c, int r, const npu::NpuConfig& cfg) {
    Expect e;
    uint64_t transfers = 0;
    auto move = [&](uint64_t n) {
        e.bytes += n;
        e.transfer += (n + 7) / 8;
        ++transfers;
    };
    const int bands = (g.oh + r - 1) / r;
    bool input_once_loaded = false;
    for (int c0 = 0; c0 < g.cout; c0 += c) {
        const int cg = std::min(c, g.cout - c0);
        move((c0 == 0 ? 8 + g.hdr() : 0) + g.params(cg));
        for (int y0 = 0; y0 < g.oh; y0 += r) {
            const int y1 = std::min(g.oh, y0 + r);
            const int iy0 = std::max(0, y0 * g.sh - g.pt), iy1 = std::min(g.h, (y1 - 1) * g.sh - g.pt + g.fh);
            const bool shared_input = (g.type == LayerType::Conv2d || g.type == LayerType::FullyConnected) && bands == 1;
            if (!shared_input || !input_once_loaded)
                move(static_cast<uint64_t>(iy1 - iy0) * static_cast<uint64_t>(g.w) * static_cast<uint64_t>(g.cin_of(cg)));
            input_once_loaded = true;
            e.compute += 2 + g.compute(cg, y1 - y0, cfg.n);  // 每一塊等一次：第一個值從 SRAM 讀出來要 2 個週期
            move(static_cast<uint64_t>(y1 - y0) * static_cast<uint64_t>(g.ow) * static_cast<uint64_t>(cg));
            ++e.tiles;
        }
    }
    e.wait = npu::kNpuStartCycles + 16 * transfers;
    e.total = e.compute + e.transfer + e.wait;
    return e;
}

// 規格 8.2：c 取最大、再取最大的 r；都不行就是 0。
std::pair<int, int> choose(const Geo& g, const npu::NpuConfig& cfg) {
    const int u = g.type == LayerType::Depthwise ? g.mult : 1;
    for (int c = g.cout; c >= u; c -= u) {
        if (!g.fits(c, 1, cfg)) continue;
        int r = 1;
        while (r < g.oh && g.fits(c, r + 1, cfg)) ++r;
        return {c, r};
    }
    return {0, 0};
}

void check_stats(const npu::LayerStats& st, const Expect& e, const std::string& what) {
    EXPECT_EQ(st.compute_cycles, e.compute) << what;
    EXPECT_EQ(st.transfer_cycles, e.transfer) << what;
    EXPECT_EQ(st.wait_cycles, e.wait) << what;
    EXPECT_EQ(st.total_cycles, e.total) << what;
    EXPECT_EQ(st.ext_bytes, e.bytes) << what;
    EXPECT_EQ(st.tiles, e.tiles) << what;
}

npu::Model tiny_cnn() { return npu::Model::load(std::string(BITEXACT_MODEL_DIR) + "/tiny_cnn.bin"); }
npu::TestImages images() { return npu::load_test_images(std::string(BITEXACT_MODEL_DIR) + "/test_inputs.bin"); }

TEST(Dma, CountsTransfersBeatsAndBytes) {
    npu::Dma d;
    EXPECT_EQ(d.move(npu::DmaKind::Record, 220), dma(220));
    EXPECT_EQ(d.move(npu::DmaKind::Input, 40), dma(40));
    EXPECT_EQ(d.move(npu::DmaKind::Output, 1), dma(1));
    EXPECT_EQ(d.stats().transfers, 3u);
    EXPECT_EQ(d.stats().beats, 28u + 5u + 1u);
    EXPECT_EQ(d.stats().bytes[static_cast<int>(npu::DmaKind::Record)], 220u);
    EXPECT_EQ(d.stats().bytes[static_cast<int>(npu::DmaKind::Input)], 40u);
    EXPECT_EQ(d.stats().bytes[static_cast<int>(npu::DmaKind::Output)], 1u);
    EXPECT_EQ(d.stats().cycles(), dma(220) + dma(40) + dma(1));
}

// 規格 9.2 的手算例子 D：第 0 層，WBUF 256、OBUF 256 → 一組、兩段，輸入列 0–4 與 3–7。
TEST(Tiling, ExampleDMatchesTheSpec) {
    const auto model = tiny_cnn();
    const auto imgs = images();
    npu::NpuConfig cfg;
    cfg.wbuf = 256;
    cfg.obuf = 256;
    const npu::Layer& L = model.layers()[0];
    const npu::TilePlan plan = npu::plan_tiles(npu::layer_geometry(L, imgs.images[0]), cfg);
    EXPECT_EQ(plan.c, 8);
    EXPECT_EQ(plan.r, 4);
    ASSERT_EQ(plan.tiles.size(), 2u);
    EXPECT_EQ(plan.tiles[0].iy0, 0);
    EXPECT_EQ(plan.tiles[0].iy1, 5);
    EXPECT_EQ(plan.tiles[1].iy0, 3);
    EXPECT_EQ(plan.tiles[1].iy1, 8);

    npu::LayerStats st;
    Tensor<int32_t> acc(Shape{1, 1, 1, 1}), want_acc(Shape{1, 1, 1, 1});
    const auto got = npu::cycle_conv2d(imgs.images[0], L.weights, L.bias, L.conv, cfg, &st, &acc);
    const auto want = npu::conv2d(imgs.images[0], L.weights, L.bias, L.conv, &want_acc);
    EXPECT_EQ(got.data(), want.data());
    EXPECT_EQ(acc.data(), want_acc.data());
    EXPECT_EQ(st.compute_cycles, 296u);
    EXPECT_EQ(st.transfer_cycles, 102u);
    EXPECT_EQ(st.wait_cycles, 84u);
    EXPECT_EQ(st.total_cycles, 482u);
    EXPECT_EQ(st.ext_bytes, 812u);
    EXPECT_EQ(st.tiles, 2u);
}

// 隨機的層 × 隨機的緩衝區大小：塊的大小照 8.2 的規則、結果等於功能模型、週期與流量等於公式；
// 連最小的塊都放不下時丟 ERR_TOO_LARGE。
TEST(Tiling, SameResultsAndFormulaForManyBufferSizes) {
    uint32_t s = 4242;
    auto rnd = [&](int lo, int hi) {
        s = s * 1103515245u + 12345u;
        return lo + static_cast<int>((s >> 8) % static_cast<uint32_t>(hi - lo + 1));
    };
    auto fill = [&](Tensor<int8_t>& t, int lo, int hi) {
        for (auto& v : t.data()) v = static_cast<int8_t>(rnd(lo, hi));
    };
    int tiled = 0, rejected = 0;
    for (int t = 0; t < 150; ++t) {
        npu::NpuConfig cfg;
        cfg.n = rnd(1, 4);
        cfg.ibuf = static_cast<size_t>(rnd(4, 400));
        cfg.wbuf = static_cast<size_t>(rnd(20, 600));
        cfg.obuf = static_cast<size_t>(rnd(2, 300));
        cfg.acc_rows = rnd(2, 64);
        const int h = rnd(1, 12), w = rnd(1, 9), c = rnd(1, 6), cout = rnd(1, 9), fh = rnd(1, 3), fw = rnd(1, 3);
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
        const int oh = npu::conv_output_size(h, fh, p.stride_h, p.padding);
        const int ow = npu::conv_output_size(w, fw, p.stride_w, p.padding);
        if (oh < 1 || ow < 1) continue;
        const int pt = npu::conv_padding_before(h, fh, p.stride_h, p.padding);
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
        // 一種層跑一次：choose() 說放不下就要丟 TOO_LARGE，否則結果、週期、流量都要對。
        auto run = [&](const Geo& g, const std::string& what, auto&& cycle, auto&& functional) {
            const auto [cc, rr] = choose(g, cfg);
            npu::LayerStats st;
            if (cc == 0) {
                try {
                    cycle(&st);
                    ADD_FAILURE() << what << "：沒有拒收";
                } catch (const npu::NpuError& e) {
                    EXPECT_EQ(e.code, NPU_ERR_TOO_LARGE) << what;
                }
                ++rejected;
                return;
            }
            const auto got = cycle(&st);
            ASSERT_EQ(got.data(), functional().data()) << what;
            check_stats(st, expect(g, cc, rr, cfg), what);
            if (st.tiles > 1) ++tiled;
        };
        const std::string tag = "第 " + std::to_string(t) + " 組 ";
        {
            Tensor<int8_t> f(Shape{cout, fh, fw, c});
            fill(f, -127, 127);
            const auto bias = per_channel(cout);
            Geo g{LayerType::Conv2d, h, w, c, oh, ow, cout, fh, fw, p.stride_h, pt, 1};
            run(g, tag + "conv2d", [&](npu::LayerStats* st) { return npu::cycle_conv2d(in, f, bias, p, cfg, st); },
                [&] { return npu::conv2d(in, f, bias, p); });
        }
        {
            p.depth_multiplier = rnd(1, 2);
            const int dc = c * p.depth_multiplier;
            Tensor<int8_t> f(Shape{1, fh, fw, dc});
            fill(f, -127, 127);
            const auto bias = per_channel(dc);
            Geo g{LayerType::Depthwise, h, w, c, oh, ow, dc, fh, fw, p.stride_h, pt, p.depth_multiplier};
            run(g, tag + "depthwise",
                [&](npu::LayerStats* st) { return npu::cycle_depthwise_conv2d(in, f, bias, p, cfg, st); },
                [&] { return npu::depthwise_conv2d(in, f, bias, p); });
            p.depth_multiplier = 1;
        }
        {
            const int k = h * w * c;
            Tensor<int8_t> f(Shape{cout, 1, 1, k});
            fill(f, -127, 127);
            const auto bias = per_channel(cout);
            Geo g{LayerType::FullyConnected, 1, 1, k, 1, 1, cout};
            run(g, tag + "fully_connected",
                [&](npu::LayerStats* st) { return npu::cycle_fully_connected(in, f, bias, p, cfg, st); },
                [&] { return npu::fully_connected(in, f, bias, p); });
        }
        {
            const npu::PoolParams pp{fh, fw, p.stride_h, p.stride_w, p.padding, p.act_min, p.act_max};
            Geo g{LayerType::MaxPool, h, w, c, oh, ow, c, fh, fw, p.stride_h, pt, 1};
            run(g, tag + "max_pool", [&](npu::LayerStats* st) { return npu::cycle_max_pool(in, pp, cfg, st); },
                [&] { return npu::max_pool(in, pp); });
            g.type = LayerType::AvgPool;
            run(g, tag + "avg_pool", [&](npu::LayerStats* st) { return npu::cycle_avg_pool(in, pp, cfg, st); },
                [&] { return npu::avg_pool(in, pp); });
        }
        {
            Geo g{LayerType::Relu, h, w, c, h, w, c};
            run(g, tag + "relu",
                [&](npu::LayerStats* st) { return npu::cycle_relu(in, p.input_zero_point, cfg, st); },
                [&] { return npu::relu(in, p.input_zero_point); });
        }
    }
    // 這組亂數要真的測到切塊與拒收兩種情況。
    EXPECT_GT(tiled, 100);
    EXPECT_GT(rejected, 20);
}

// 規格 8.3：只有 conv2d、全連接、而且只有一段列帶時才不重搬輸入。圖比濾波器矮時，
// 相鄰兩段要的輸入列會一樣（都被夾到圖裡），照樣要各搬一次。
TEST(Tiling, InputReloadFollowsTheSpecRule) {
    Tensor<int8_t> in(Shape{1, 2, 2, 1});
    in.data() = {10, -20, 30, -40};
    Tensor<int8_t> f(Shape{8, 3, 3, 1});
    for (size_t i = 0; i < f.data().size(); ++i) f.data()[i] = static_cast<int8_t>(static_cast<int>(i % 11) - 5);
    npu::ConvParams p;
    p.padding = npu::Padding::Same;
    p.output_multiplier.assign(8, 1 << 30);
    p.output_shift.assign(8, -4);
    const std::vector<int32_t> bias(8, 7);
    npu::NpuConfig cfg;
    cfg.obuf = 16;  // 1 列 × 2 × 8 = 16：r = 1，兩段；兩段要的輸入列都是 [0, 2)
    const Geo g{LayerType::Conv2d, 2, 2, 1, 2, 2, 8, 3, 3, 1, 1, 1};
    const auto [c, r] = choose(g, cfg);
    ASSERT_EQ(c, 8);
    ASSERT_EQ(r, 1);
    npu::LayerStats st;
    const auto got = npu::cycle_conv2d(in, f, bias, p, cfg, &st);
    EXPECT_EQ(got.data(), npu::conv2d(in, f, bias, p).data());
    check_stats(st, expect(g, c, r, cfg), "圖比濾波器矮的 conv2d");
}

// 整層放得進時只有一塊，和 Step 15（規格 9.1 的表）完全相同。
TEST(Tiling, OneTileWhenTheLayerFits) {
    const auto model = tiny_cnn();
    std::vector<npu::LayerStats> st;
    npu::run_model_cycle(model, images().images[0], npu::NpuConfig{}, &st);
    ASSERT_EQ(st.size(), 7u);
    uint64_t total = 0;
    for (const auto& x : st) {
        EXPECT_EQ(x.tiles, 1u);
        EXPECT_EQ(x.total_cycles, x.compute_cycles + x.transfer_cycles + x.wait_cycles);
        total += x.total_cycles;
    }
    EXPECT_EQ(total, 2609u);
}

// 小 CNN、緩衝區各 256 位元組：每一層都要切，前 20 張每一層都和功能模型逐位元相同。
TEST(Tiling, TinyCnnWithSmallBuffersMatchesTheFunctionalModel) {
    const auto model = tiny_cnn();
    const auto imgs = images();
    npu::NpuConfig cfg;
    cfg.ibuf = cfg.wbuf = cfg.obuf = 256;
    for (size_t i = 0; i < 20; ++i) {
        std::vector<npu::LayerStats> st;
        const auto got = npu::run_model_cycle(model, imgs.images[i], cfg, &st);
        const auto want = model.run(imgs.images[i]);
        ASSERT_EQ(got.size(), want.size());
        for (size_t k = 0; k < got.size(); ++k) {
            ASSERT_EQ(got[k].out.data(), want[k].out.data()) << "影像 " << i << " 第 " << k << " 層";
            if (want[k].acc) {
                ASSERT_EQ(got[k].acc->data(), want[k].acc->data()) << "影像 " << i << " 第 " << k << " 層";
            }
        }
        if (i == 0) {
            uint64_t multi = 0;
            for (const auto& x : st) multi += x.tiles > 1;
            EXPECT_GE(multi, 3u) << "緩衝區 256 位元組時，至少要有 3 層真的切了";
        }
    }
}

// 規格 8.2：c 降到最小、1 列也放不下 → ERR_TOO_LARGE，訊息說出第幾層。
TEST(Tiling, TooLargeWhenOneRowDoesNotFit) {
    const auto model = tiny_cnn();
    npu::NpuConfig cfg;
    cfg.obuf = 4;  // 第 0 層 1 列 × 1 個通道 = 8 位元組
    try {
        npu::run_model_cycle(model, images().images[0], cfg);
        FAIL() << "沒有拒收";
    } catch (const npu::NpuError& e) {
        EXPECT_EQ(e.code, NPU_ERR_TOO_LARGE);
        EXPECT_NE(std::string(e.what()).find("第 0 層"), std::string::npos) << e.what();
    }
}

}  // namespace
