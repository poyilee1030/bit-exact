// 隨機的層（test/random_layer.h）：功能模型、架構模型、RTL 三個一起跑，答案、累加值、週期、搬運的位元組都要相同。
//
// 失敗時印出種子。只跑那一層：BITEXACT_RTL_SEED=<種子> build/dev/test/rtl/bitexact_rtl_tests --gtest_filter='NpuRandom.*'
// BITEXACT_RTL_LAYERS=<幾層> 改數目（預設 1000）；BITEXACT_RTL_FIRST=<種子> 從哪個種子開始（預設 1）。
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "../random_layer.h"
#include "../shrink_layer.h"
#include "bitexact/npu/conv.h"
#include "layer_dut.h"

namespace {
namespace npu = bitexact::npu;
using bitexact::rtl_test::LayerDut;
using bitexact::rtl_test::LayerRun;
using bitexact::rtl_test::Places;
using bitexact::rtl_test::Window;
using bitexact::test::LayerGenerator;
using bitexact::test::RandomLayer;
using npu::LayerType;
using npu::Tensor;
using bitexact::test::LayerPlan;

// 功能模型：Phase 3 的函式，和架構模型沒有共用計算的程式。
npu::LayerOutput functional(const npu::Layer& L, const Tensor<int8_t>& in) {
    Tensor<int32_t> acc(npu::Shape{});
    switch (L.type) {
        case LayerType::Conv2d: { auto out = npu::conv2d(in, L.weights, L.bias, L.conv, &acc); return {std::move(out), std::move(acc)}; }
        case LayerType::Depthwise: { auto out = npu::depthwise_conv2d(in, L.weights, L.bias, L.conv, &acc); return {std::move(out), std::move(acc)}; }
        case LayerType::FullyConnected: { auto out = npu::fully_connected(in, L.weights, L.bias, L.conv, &acc); return {std::move(out), std::move(acc)}; }
        case LayerType::MaxPool: return {npu::max_pool(in, L.pool), std::nullopt};
        case LayerType::AvgPool: return {npu::avg_pool(in, L.pool), std::nullopt};
        case LayerType::Relu: return {npu::relu(in, L.relu_zero_point), std::nullopt};
    }
    throw std::logic_error("不認得的層");
}

std::string at(const npu::LayerGeometry& g, size_t i) {
    const auto c = static_cast<size_t>(g.cout), w = static_cast<size_t>(g.ow);
    return "座標 (y=" + std::to_string(i / (c * w)) + ", x=" + std::to_string(i / c % w) + ", c=" + std::to_string(i % c) + ")";
}

// 一層：三個都相同回傳空字串，否則說第一個不同在哪裡。stall 不是 0：外部記憶體快慢不定，總週期不比。
std::string compare(LayerDut& dut, const RandomLayer& r, const Places& where, uint32_t stall, bool& overflowed, const Window& window = {}) {
    const npu::LayerConfig cfg = npu::layer_config(r.layer, r.geometry);
    std::vector<uint8_t> record(static_cast<size_t>(cfg.header_bytes), 0xEE);
    for (uint8_t b : npu::weight_buffer(r.layer)) record.push_back(b);

    std::optional<npu::LayerOutput> want;
    try {
        want = functional(r.layer, r.input);
    } catch (const std::overflow_error&) {
        overflowed = true;
    }
    npu::LayerStats st;
    Tensor<int32_t> cycle_acc(npu::Shape{});
    if (want) {
        const Tensor<int8_t> out = npu::run_layer_cycle(r.layer, r.input, npu::NpuConfig{}, &st, want->acc ? &cycle_acc : nullptr);
        if (out.data() != want->out.data()) return "架構模型的輸出和功能模型不同";
        if (want->acc && cycle_acc.data() != want->acc->data()) return "架構模型的累加值和功能模型不同";
    } else {  // 溢位：兩個模型都丟例外；時間不受影響（規格 7.2），所以拿 bias 全 0 的同一層來量
        bool cycle_too = false;
        try {
            npu::run_layer_cycle(r.layer, r.input, npu::NpuConfig{});
        } catch (const std::overflow_error&) {
            cycle_too = true;
        }
        if (!cycle_too) return "overflow：功能模型溢位，架構模型沒有";
        npu::Layer calm = r.layer;
        std::fill(calm.bias.begin(), calm.bias.end(), 0);
        npu::run_layer_cycle(calm, r.input, npu::NpuConfig{}, &st);
    }

    const LayerRun got = dut.run(cfg, record, r.input.data(), st.total_cycles * 4 + 5000, stall, where, window);
    if (!got.memory_error.empty()) return "外部記憶體：" + got.memory_error;
    if (!got.finished) return "一直沒有做完（done 沒有舉起來）";
    if (got.refused) return "被 DMA 視窗擋下來";
    if (got.overflow != overflowed) return std::string("overflow：RTL ") + (got.overflow ? "1" : "0") + "，功能模型 " + (overflowed ? "1" : "0");
    for (size_t i = 0; want && i < got.out.size(); ++i) {
        if (want->acc && (got.writes[i] != 1 || got.acc[i] != want->acc->data()[i]))
            return "累加值，" + at(r.geometry, i) + "：RTL " + std::to_string(got.acc[i]) + "（寫了 " + std::to_string(got.writes[i]) +
                   " 次），模型 " + std::to_string(want->acc->data()[i]);
        if (got.out[i] != want->out.data()[i])
            return "輸出，" + at(r.geometry, i) + "：RTL " + std::to_string(got.out[i]) + "，模型 " + std::to_string(want->out.data()[i]);
    }
    if (got.stray || !LayerDut::clean(got)) return "寫到輸出區以外";
    uint64_t bytes = 0;
    for (const auto& t : got.transfers) bytes += t.bytes;
    if (got.compute != st.compute_cycles || bytes != st.ext_bytes || (!stall && got.cycles != st.total_cycles))
        return "計算週期、位元組、總週期：RTL " + std::to_string(got.compute) + "、" + std::to_string(bytes) + "、" + std::to_string(got.cycles) +
               "，架構模型 " + std::to_string(st.compute_cycles) + "、" + std::to_string(st.ext_bytes) + "、" + std::to_string(st.total_cycles);
    return "";
}

// 三塊資料隨便放：在任何一個 64 KB 的區塊裡，從任何位元組開始（所以多半沒有對齊），先後也隨機。
Places random_places(std::mt19937_64& rng, const npu::LayerConfig& c, size_t input_bytes) {
    Places p{};
    p.base = static_cast<uint32_t>(rng()) & 0xFFFF0000;
    const size_t need = static_cast<size_t>(c.record_bytes + c.out_bytes) + input_bytes + 3 * 8 + 3 * 255;
    uint32_t at = p.base + static_cast<uint32_t>(rng() % (0x10000 - need));
    const auto place = [&](size_t bytes) {
        at += static_cast<uint32_t>(rng() % 256);
        const uint32_t here = at;
        at += static_cast<uint32_t>(bytes) + 8;  // 後面留 8 個位元組放記號
        return here;
    };
    uint32_t* const order[3][3] = {{&p.record, &p.input, &p.output}, {&p.output, &p.record, &p.input}, {&p.input, &p.output, &p.record}};
    for (uint32_t* which : order[rng() % 3])
        // 輸入要留整張圖的位置：valid padding 時 in_bytes 可能比較小（最後幾列用不到，不搬）。
        *which = place(which == &p.input ? input_bytes : static_cast<size_t>(which == &p.record ? c.record_bytes : c.out_bytes));
    return p;
}

// 三塊資料剛好放得進的視窗：最前面那一塊的第一個位元組，到最後面那一塊的最後一個。
Window exact_window(const Places& p, const npu::LayerConfig& c) {
    const auto end = [](uint32_t at, int n) { return at + static_cast<uint32_t>(n) - 1; };
    return {std::min({p.record, p.input, p.output}), std::max({end(p.record, c.record_bytes), end(p.input, c.in_whole), end(p.output, c.out_bytes)})};
}

// 視窗從頭或從尾少掉 1 到 300 個位元組：應該 4 個週期就結束，外部記憶體一次都沒有碰。
std::string cut_window(LayerDut& dut, const RandomLayer& r, const Places& where, Window w, std::mt19937_64& rng) {
    const auto by = static_cast<uint32_t>(1 + (rng() % 2 ? 0 : rng() % 300));
    if (rng() % 2) w.base += by;
    else w.limit -= by;
    const npu::LayerConfig cfg = npu::layer_config(r.layer, r.geometry);
    const LayerRun got = dut.run(cfg, std::vector<uint8_t>(static_cast<size_t>(cfg.record_bytes), 0x77), r.input.data(), 1000, 0, where, w);
    if (!got.finished || !got.refused) return "視窗少了 " + std::to_string(by) + " 個位元組，沒有擋下來";
    if (got.cycles != npu::kNpuStartCycles || !got.transfers.empty() || !got.untouched) return "擋下來了，卻碰過外部記憶體，或不是 4 個週期";
    return "";
}

uint64_t env(const char* name, uint64_t fallback) {
    const char* v = std::getenv(name);
    if (!v) return fallback;
    const std::string s(v);
    if (s.empty() || s.size() > 18 || s.find_first_not_of("0123456789") != std::string::npos)
        throw std::invalid_argument(std::string(name) + " 要是整數，不是「" + s + "」");
    return std::stoull(s);
}

// 哪一種不同：compare() 的訊息裡，第一個標點之前的字。
std::string kind_of(const std::string& d) {
    size_t end = d.size();
    for (const char* mark : {"，", "："}) end = std::min(end, d.find(mark));
    return d.substr(0, end);
}

// 一個形狀、一組數值，單獨跑：新的電路、固定的位址、照規格的記憶體。回傳不同在哪裡；相同是空字串。
// name 是波形與覆蓋率的檔名：每一層要不同，不然後面的蓋掉前面的。
std::string run_alone(const bitexact::test::ShrunkLayer& s, const std::string& name, std::string* what = nullptr, bool quiet = false, bool tight = false) {
    const RandomLayer r = LayerGenerator(s.values).fill(s.plan);
    if (npu::plan_tiles(r.geometry, npu::NpuConfig{}).tiles.size() != 1) throw npu::NpuError(0, "放不進緩衝區");
    if (what) *what = bitexact::test::describe(r);
    LayerDut dut(name);
    if (quiet) dut.ignore_assertions();
    bool overflowed = false;
    const Places p{0, LayerDut::kRecord, LayerDut::kInput, LayerDut::kOutput};
    return compare(dut, r, p, 0, overflowed, tight ? exact_window(p, r.config()) : Window{});
}

// 比出不同的那一層縮到最小：形狀變小、數值換 8 組，只要有一組還是同一種不同就算。單獨跑不會錯（例如和上一層有關）時說縮不了。
std::string shrink(const LayerPlan& plan, const std::string& d, bool tight) {
    bitexact::test::ShrunkLayer best{plan, 0};
    std::string found;
    // 形狀變小，運算量不一定變小（stride 變 1，輸出就變多）：比原本還慢、又超過產生器上限的不試。
    const int64_t limit = std::max(LayerGenerator::kMaxSteps, LayerGenerator::steps(LayerGenerator(1).fill(plan).geometry));
    const auto fails = [&](const LayerPlan& p) {
        for (uint64_t v = 1; v <= 8; ++v) {
            try {
                if (LayerGenerator::steps(LayerGenerator(v).fill(p).geometry) > limit) return false;
                const std::string e = run_alone({p, v}, "npu_shrink", nullptr, true, tight);
                if (!e.empty() && kind_of(e) == kind_of(d)) {
                    best = {p, v}, found = e;
                    return true;
                }
            } catch (const npu::NpuError&) {
                return false;
            } catch (const std::invalid_argument&) {
                return false;
            }
        }
        return false;
    };
    if (!fails(plan)) return "沒有縮短：單獨跑這一層（記憶體照規格、固定的位址）不會錯，和前一層、記憶體的快慢或位址有關";
    bitexact::test::shrink_plan(plan, fails);
    std::string what;
    run_alone(best, "npu_shrink", &what, true, tight);
    return "縮短：" + what + "\n    " + found + "\n    只跑它：BITEXACT_RTL_PLAN='" + to_text(best) +
           "' build/dev/test/rtl/bitexact_rtl_tests --gtest_filter='NpuRandom.Shrunk*'";
}

TEST(NpuRandom, ShrinkFindsTheSmallestShape) {
    using bitexact::test::to_text;
    int asked = 0;
    const LayerPlan big{.type = LayerType::Conv2d, .in = {1, 12, 9, 24}, .fh = 5, .fw = 4, .sh = 2, .sw = 3, .pad = npu::Padding::Same, .cout = 17};
    const LayerPlan small = bitexact::test::shrink_plan(big, [&](const LayerPlan& p) { return ++asked, p.in.c > 8 && p.fh >= 3; });
    EXPECT_EQ(to_text({small, 7}), "conv2d 1 1 9 3 1 1 1 valid 1 1 7");
    EXPECT_LT(asked, 60);
    EXPECT_EQ(to_text(bitexact::test::parse_layer(to_text({big, 3}))), to_text({big, 3}));
    for (const char* bad : {"", "conv2d 1 1", "conv3d 1 1 9 3 1 1 1 valid 1 1 7", "conv2d 1 1 9 3 1 1 1 full 1 1 7", "conv2d 1 1 9 3 1 1 1 valid 1 1 7 8"})
        EXPECT_THROW(bitexact::test::parse_layer(bad), std::invalid_argument) << bad;
}

// 以前抓到過的錯，縮短後的層。BITEXACT_RTL_PLAN 給一行就只跑那一行。
TEST(NpuRandom, ShrunkLayers) {
    std::vector<std::string> lines;
    if (const char* one = std::getenv("BITEXACT_RTL_PLAN")) {
        lines.emplace_back(one);
    } else {
        std::ifstream in(BITEXACT_VECTOR_DIR "/shrunk_layers.txt");
        for (std::string l; std::getline(in, l);)
            if (!l.empty() && l[0] != '#') lines.push_back(l);
    }
    ASSERT_FALSE(lines.empty());
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        std::string what;
        const std::string d = run_alone(bitexact::test::parse_layer(l), "npu_shrunk_" + std::to_string(i + 1), &what);
        EXPECT_TRUE(d.empty()) << "第一個不同：" << d << "\n  " << what << "\n  " << l;
    }
}

TEST(NpuRandom, SameSeedSameLayer) {
    const RandomLayer a = LayerGenerator(42).next(), b = LayerGenerator(42).next(), c = LayerGenerator(43).next();
    EXPECT_EQ(bitexact::test::describe(a), bitexact::test::describe(b));
    EXPECT_EQ(a.input.data(), b.input.data());
    EXPECT_EQ(a.layer.weights.data(), b.layer.weights.data());
    EXPECT_NE(bitexact::test::describe(a), bitexact::test::describe(c));
}

// 每一種大小的上限：1000 層裡碰到的機會太小，直接寫出來（覆蓋率列出沒動過的高位元之後補的）。數值照樣隨機。
TEST(NpuRandom, LargestShapes) {
    using P = npu::Padding;
    const LayerPlan plans[] = {
        {.type = LayerType::MaxPool, .in = {1, 1024, 1, 1}, .fh = 1024, .sh = 1024},                 // 窗口、stride 都是 1024，直的
        {.type = LayerType::MaxPool, .in = {1, 1, 1024, 1}, .fw = 1024, .sw = 1024},                 // 橫的
        {.type = LayerType::AvgPool, .in = {1, 64, 128, 1}, .fh = 64, .fw = 128},                    // 一個平均值 8192 格
        {.type = LayerType::AvgPool, .in = {1, 1, 1, 8}, .fh = 1024, .pad = P::Same},                // 窗口的上半在圖外
        {.type = LayerType::AvgPool, .in = {1, 1, 1, 8}, .fw = 1024, .pad = P::Same},                // 左半在圖外
        {.type = LayerType::AvgPool, .in = {1, 1, 1023, 8}, .fw = 1023},                             // 1023：低 10 個位元都是 1
        {.type = LayerType::Relu, .in = {1, 1024, 1, 8}},
        {.type = LayerType::Relu, .in = {1, 1, 1024, 8}},
        {.type = LayerType::Relu, .in = {1, 1023, 1, 8}},
        {.type = LayerType::Relu, .in = {1, 1, 1023, 8}},
        {.type = LayerType::Relu, .in = {1, 1, 1, 1024}},
        {.type = LayerType::FullyConnected, .in = {1, 1, 1, 1}, .cout = 630},                        // M 的上限：630 × (1 + 12) = 8190
        {.type = LayerType::Depthwise, .in = {1, 1, 1, 630}},                                        // 630 次矩陣乘法
        {.type = LayerType::Conv2d, .in = {1, 1024, 1, 1}, .fh = 1024, .sh = 1024, .pad = P::Same},
        {.type = LayerType::Conv2d, .in = {1, 1, 1024, 1}, .fw = 1024, .sw = 1024, .pad = P::Same},
        {.type = LayerType::Conv2d, .in = {1, 16, 16, 32}, .cout = 32},                              // P = 256，IBUF、OBUF 都填滿
    };
    LayerDut dut("npu_largest");
    LayerGenerator values(1);
    for (const LayerPlan& p : plans) {
        const RandomLayer r = values.fill(p);
        ASSERT_EQ(npu::plan_tiles(r.geometry, npu::NpuConfig{}).tiles.size(), 1U) << bitexact::test::describe(r);
        bool overflowed = false;
        const std::string d = compare(dut, r, Places{0, LayerDut::kRecord, LayerDut::kInput, LayerDut::kOutput}, 0, overflowed);
        EXPECT_TRUE(d.empty()) << "第一個不同：" << d << "\n  " << bitexact::test::describe(r);
    }
}

TEST(NpuRandom, ThreeModelsAgree) {
    LayerDut dut("npu_random");  // 同一個電路從頭跑到尾：上一層留下來的狀態不能影響下一層
    const bool one = std::getenv("BITEXACT_RTL_SEED") != nullptr;
    const uint64_t first = one ? env("BITEXACT_RTL_SEED", 0) : env("BITEXACT_RTL_FIRST", 1), layers = one ? 1 : env("BITEXACT_RTL_LAYERS", 1000);
    ASSERT_GT(layers, 0U) << "一層都沒跑，不能算通過";
    int kinds[7] = {}, overflows = 0, aborted = 0, stalled = 0;
    uint64_t cycles = 0;
    for (uint64_t seed = first; seed < first + layers; ++seed) {
        const RandomLayer r = LayerGenerator(seed).next();
        std::mt19937_64 rng(seed ^ 0x5EED);  // 怎麼跑（記憶體的快慢、要不要中止）也由種子決定
        const auto stall = static_cast<uint32_t>(rng() % 4 == 0 ? rng() % 1000 + 1 : 0);
        const Places where = random_places(rng, r.config(), r.input.data().size());
        if (rng() % 8 == 0) {  // 做到一半中止，再從頭跑一次
            const npu::LayerConfig cfg = npu::layer_config(r.layer, r.geometry);
            const std::vector<uint8_t> junk(static_cast<size_t>(cfg.record_bytes), 0x77);
            npu::LayerStats st;
            npu::Layer calm = r.layer;
            std::fill(calm.bias.begin(), calm.bias.end(), 0);  // 只是要知道這一層多長，不要溢位
            npu::run_layer_cycle(calm, r.input, npu::NpuConfig{}, &st);
            const uint64_t when = rng() % 8 == 0 ? rng() % 3 : rng() % (st.total_cycles + 1);  // 從頭到尾任何一個週期
            dut.run(cfg, junk, r.input.data(), when, 0, where);
            dut.reset();
            ++aborted;
        }
        bool overflowed = false;
        // 一半的層把 DMA 視窗設到剛好貼齊，答案與週期不能變；每一層之前先用少一截的視窗試一次，電路要擋下來。
        const bool tight = rng() % 2;
        const Window exact = exact_window(where, r.config()), window = tight ? exact : Window{};
        const std::string escaped = cut_window(dut, r, where, exact, rng);
        ASSERT_TRUE(escaped.empty()) << "第一個不同：種子 " << seed << "：" << escaped << "\n  " << bitexact::test::describe(r)
                                     << "\n  只跑這一層：BITEXACT_RTL_SEED=" << seed << " build/dev/test/rtl/bitexact_rtl_tests --gtest_filter='NpuRandom.*'";
        const uint64_t begin = dut.now();
        const std::string d = compare(dut, r, where, stall, overflowed, window);
        ASSERT_TRUE(d.empty()) << "第一個不同：種子 " << seed << "：" << d << "\n  " << bitexact::test::describe(r)
                               << (stall ? "、記憶體快慢不定" : "") << (tight ? "、視窗剛好貼齊" : "") << "\n  這一層是模擬的週期 " << begin << " 到 " << dut.now()
                               << "（斷言印的時間 ÷ 10 是週期）\n  只跑這一層：BITEXACT_RTL_SEED=" << seed
                               << " build/dev/test/rtl/bitexact_rtl_tests --gtest_filter='NpuRandom.*'\n  " << shrink(r.plan, d, tight);
        ASSERT_FALSE(HasFailure()) << "第一個不同：種子 " << seed << "：答案都對，但有斷言違規\n  " << bitexact::test::describe(r);
        ++kinds[static_cast<int>(r.layer.type)];
        overflows += overflowed;
        stalled += stall != 0;
        npu::LayerStats st;
        if (!overflowed) npu::run_layer_cycle(r.layer, r.input, npu::NpuConfig{}, &st);
        cycles += st.total_cycles;
    }
    std::cout << "隨機 " << layers << " 層（種子 " << first << " 起）：conv2d " << kinds[1] << "、depthwise " << kinds[2] << "、max " << kinds[3]
              << "、avg " << kinds[4] << "、relu " << kinds[5] << "、全連接 " << kinds[6] << "；溢位 " << overflows << "、中止再跑 " << aborted
              << "、記憶體快慢不定 " << stalled << "；" << cycles << " 個週期\n";
}
}  // namespace
