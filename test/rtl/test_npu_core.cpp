// rtl/npu_core.sv：一層從外部記憶體讀進來、寫回去。輸出、每一次搬運的位址與長度、總週期都和架構模型相同。
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "bitexact/npu/mac_array.h"
#include "bitexact/npu/model.h"
#include "bitexact/npu/tiling.h"
#include "layer_dut.h"

namespace {
namespace npu = bitexact::npu;
using bitexact::rtl_test::LayerDut;
using bitexact::rtl_test::LayerRun;
using bitexact::rtl_test::Transfer;
using npu::Shape;
using npu::Tensor;

const std::string kModels = BITEXACT_MODEL_DIR;

// 模型檔裡每一層的整筆紀錄（種類、長度、內容），原封不動：RTL 讀的就是韌體交給 NPU 的那些位元組。
std::vector<std::vector<uint8_t>> records() {
    std::ifstream f(kModels + "/tiny_cnn.bin", std::ios::binary);
    const std::vector<char> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const std::vector<uint8_t> d(raw.begin(), raw.end());
    std::vector<std::vector<uint8_t>> out;
    for (size_t at = 32; at + 8 <= d.size();) {  // 檔頭 32 位元組（docs/model-format.md）
        const size_t n = 8 + (size_t{d[at + 4]} | size_t{d[at + 5]} << 8 | size_t{d[at + 6]} << 16);
        out.emplace_back(d.begin() + static_cast<std::ptrdiff_t>(at), d.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
    }
    return out;
}

// 一層：回傳空字串表示全部相同，否則說第一個不同在哪裡。
std::string diff(const LayerRun& r, const npu::LayerConfig& c, const Tensor<int8_t>& want, const npu::LayerStats& st) {
    const std::vector<Transfer> transfers = {
        {false, LayerDut::kRecord, static_cast<uint32_t>(c.record_bytes), (c.record_bytes + 7) / 8},
        {false, LayerDut::kInput, static_cast<uint32_t>(c.in_bytes), (c.in_bytes + 7) / 8},
        {true, LayerDut::kOutput, static_cast<uint32_t>(c.out_bytes), (c.out_bytes + 7) / 8}};
    if (!r.memory_error.empty()) return "外部記憶體：" + r.memory_error;
    if (!r.finished) return "一直沒有做完（done 沒有舉起來）";
    for (size_t i = 0; i < 3; ++i) {
        const char* names[] = {"讀層紀錄", "讀輸入", "寫輸出"};
        if (i >= r.transfers.size()) return std::string("沒有") + names[i];
        if (!(r.transfers[i] == transfers[i]))
            return std::string(names[i]) + "：RTL 位址 " + std::to_string(r.transfers[i].addr) + "、" + std::to_string(r.transfers[i].bytes) +
                   " 位元組、" + std::to_string(r.transfers[i].beats) + " 筆，模型 位址 " + std::to_string(transfers[i].addr) + "、" +
                   std::to_string(transfers[i].bytes) + " 位元組、" + std::to_string(transfers[i].beats) + " 筆";
    }
    if (r.transfers.size() != 3) return "多搬了 " + std::to_string(r.transfers.size() - 3) + " 次";
    const auto C = static_cast<size_t>(want.shape().c), W = static_cast<size_t>(want.shape().w);
    for (size_t i = 0; i < want.data().size(); ++i)
        if (r.out[i] != want.data()[i])
            return "輸出座標 (y=" + std::to_string(i / (C * W)) + ", x=" + std::to_string(i / C % W) + ", c=" + std::to_string(i % C) +
                   ")：RTL " + std::to_string(r.out[i]) + "，模型 " + std::to_string(want.data()[i]);
    if (r.guard != std::vector<uint8_t>(8, 0xCC)) return "寫超過輸出區的結尾";
    const uint64_t beats = static_cast<uint64_t>(r.transfers[0].beats + r.transfers[1].beats + r.transfers[2].beats);
    if (beats != st.transfer_cycles || r.compute != st.compute_cycles || r.cycles != st.total_cycles)
        return "週期（計算、搬運、總共）：RTL " + std::to_string(r.compute) + "、" + std::to_string(beats) + "、" + std::to_string(r.cycles) +
               "，模型 " + std::to_string(st.compute_cycles) + "、" + std::to_string(st.transfer_cycles) + "、" + std::to_string(st.total_cycles);
    if (r.overflow) return "舉起了 overflow";
    return "";
}

// 小 CNN 的 7 層，規格 9.1 的表：每張 2453 個週期、4190 個位元組。
TEST(NpuCore, TinyCnn) {
    const auto model = npu::Model::load(kModels + "/tiny_cnn.bin");
    const auto images = npu::load_test_images(kModels + "/test_inputs.bin");
    const auto recs = records();
    ASSERT_EQ(recs.size(), 7u);
    const uint64_t table[7] = {388, 201, 848, 101, 255, 129, 531};
    LayerDut dut("core_TinyCnn");
    for (size_t n = 0; n < 5; ++n) {
        Tensor<int8_t> input = images.images[n];
        const auto golden = model.run(input);
        uint64_t cycles = 0, bytes = 0;
        for (size_t l = 0; l < 7; ++l) {
            const npu::Layer& L = model.layers()[l];
            const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, input));
            ASSERT_EQ(static_cast<size_t>(c.record_bytes), recs[l].size());
            npu::LayerStats st;
            npu::run_layer_cycle(L, input, npu::NpuConfig{}, &st);
            const LayerRun r = dut.run(c, recs[l], input.data(), 10000);
            const std::string d = diff(r, c, golden[l].out, st);
            ASSERT_TRUE(d.empty()) << "第一個不同：影像 " << n << "、第 " << l << " 層（" << npu::layer_name(L.type) << "）、" << d;
            EXPECT_EQ(r.cycles, table[l]) << "規格 9.1 的表，第 " << l << " 層";
            cycles += r.cycles;
            for (const Transfer& t : r.transfers) bytes += t.bytes;
            if (n == 0)
                std::cout << "第 " << l << " 層 " << npu::layer_name(L.type) << "：總共 " << r.cycles << "、計算 " << r.compute << "、搬 "
                          << r.transfers[0].bytes << " + " << r.transfers[1].bytes << " + " << r.transfers[2].bytes << " 位元組\n";
            input = golden[l].out;
        }
        EXPECT_EQ(cycles, 2453u);
        EXPECT_EQ(bytes, 4190u);
        if (n == 0) std::cout << "合計：" << cycles << " 週期、" << bytes << " 位元組\n";
    }
}

// 教學書第 25 章的例子：20 個位元組的 ReLU。4 ＋ dma(8) ＋ dma(20) ＋ 3 ＋ dma(20) ＝ 62 個週期。
std::string relu_layer(LayerDut& dut, int n) {
    npu::Layer L;
    L.type = npu::LayerType::Relu;
    L.relu_zero_point = -5;
    Tensor<int8_t> input(Shape{1, 1, 1, n});
    for (int i = 0; i < n; ++i) input.data()[static_cast<size_t>(i)] = static_cast<int8_t>(i * 13 - 100);
    npu::LayerStats st;
    const Tensor<int8_t> want = npu::run_layer_cycle(L, input, npu::NpuConfig{}, &st);
    const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, input));
    return diff(dut.run(c, std::vector<uint8_t>(8, 0xEE), input.data(), 1000), c, want, st);
}
TEST(NpuCore, TwentyBytes) {
    LayerDut dut("core_TwentyBytes");
    EXPECT_EQ(relu_layer(dut, 20), "");
}

// 搬運的長度從 1 到 17 個位元組：最後一筆不滿 8 個時，多的位元組不能寫出去。
TEST(NpuCore, EveryTransferLength) {
    LayerDut dut("core_Lengths");
    for (int n = 1; n <= 17; ++n) ASSERT_EQ(relu_layer(dut, n), "") << "第一個不同：" << n << " 個位元組";
}

// 換一塊快慢不定的記憶體：RTL 一個字不改，答案、搬運的內容與筆數都不變，只有總週期不同（決策 D108）。
TEST(NpuCore, UnevenMemory) {
    const auto model = npu::Model::load(kModels + "/tiny_cnn.bin");
    const auto images = npu::load_test_images(kModels + "/test_inputs.bin");
    const auto recs = records();
    LayerDut dut("core_UnevenMemory");
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        Tensor<int8_t> input = images.images[seed];
        const auto golden = model.run(input);
        for (size_t l = 0; l < 7; ++l) {
            const npu::Layer& L = model.layers()[l];
            const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, input));
            npu::LayerStats st;
            npu::run_layer_cycle(L, input, npu::NpuConfig{}, &st);
            const LayerRun r = dut.run(c, recs[l], input.data(), 20000, seed);
            st.total_cycles = r.cycles;  // 總週期看記憶體的快慢，這裡不比；計算週期照比
            const std::string d = diff(r, c, golden[l].out, st);
            ASSERT_TRUE(d.empty()) << "第一個不同：影像 " << seed << "、第 " << l << " 層、" << d;
            input = golden[l].out;
        }
    }
}

// 輸出位置比累加器的列數多很多的池化與 ReLU：整層照樣放得進緩衝區。
TEST(NpuCore, LargeRelu) {
    LayerDut dut("core_LargeRelu");
    npu::Layer L;
    L.type = npu::LayerType::Relu;
    L.relu_zero_point = 3;
    Tensor<int8_t> input(Shape{1, 32, 32, 8});
    for (size_t i = 0; i < input.data().size(); ++i) input.data()[i] = static_cast<int8_t>(i * 7);
    npu::LayerStats st;
    const Tensor<int8_t> want = npu::run_layer_cycle(L, input, npu::NpuConfig{}, &st);
    const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, input));
    EXPECT_EQ(c.dim_p, 1);
    EXPECT_EQ(diff(dut.run(c, std::vector<uint8_t>(8, 0xEE), input.data(), 20000), c, want, st), "");
}

// 溢位不提早結束（規格 7.2）：總週期不變，done 時 overflow = 1；接著的池化層不受影響。
TEST(NpuCore, OverflowKeepsTheTiming) {
    LayerDut dut("core_Overflow");
    npu::Layer L;
    L.type = npu::LayerType::FullyConnected;
    L.weights = Tensor<int8_t>(Shape{1, 1, 1, 1});
    L.weights.data()[0] = 1;
    L.bias = {2147483647};
    L.conv.output_multiplier = {1 << 30};
    L.conv.output_shift = {0};
    Tensor<int8_t> input(Shape{1, 1, 1, 1});
    const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, input));
    std::vector<uint8_t> record(static_cast<size_t>(c.header_bytes), 0);
    for (uint8_t b : npu::weight_buffer(L)) record.push_back(b);
    const LayerRun fits = dut.run(c, record, {0}, 1000), over = dut.run(c, record, {1}, 1000);
    EXPECT_FALSE(fits.overflow);
    EXPECT_TRUE(over.overflow);
    EXPECT_EQ(over.cycles, fits.cycles);
    npu::Layer R;
    R.type = npu::LayerType::Relu;
    EXPECT_FALSE(dut.run(npu::layer_config(R, npu::layer_geometry(R, input)), std::vector<uint8_t>(8, 0), {1}, 1000).overflow);
}
// ---- DMA 視窗（規格 7.5）。這裡沒有 NpuDevice，沒有任何 C++ 先檢查過：擋下來的就是電路。 ----

// 被擋下的一層：第 4 個週期就結束，外部記憶體一次都沒有要求過，也沒有變。
std::string refusal(const LayerRun& r) {
    if (!r.finished) return "一直沒有做完";
    if (!r.refused) return "沒有擋下來";
    if (r.cycles != npu::kNpuStartCycles) return "花了 " + std::to_string(r.cycles) + " 個週期，應該是 C_START";
    if (!r.transfers.empty()) return "擋下來了，卻要求過 " + std::to_string(r.transfers.size()) + " 次搬運";
    if (!r.untouched || !r.memory_error.empty()) return "外部記憶體被動過";
    if (r.overflow) return "舉起了 overflow";
    return "";
}

// 教學書第 54 章的波形：20 個位元組的 ReLU。先少放行輸出的最後一個位元組，再剛好貼齊。
TEST(NpuCoreWindow, TwentyBytes) {
    LayerDut dut("core_WindowTwenty");
    npu::Layer L;
    L.type = npu::LayerType::Relu;
    const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, Tensor<int8_t>(Shape{1, 1, 1, 20})));
    const bitexact::rtl_test::Places p{0x1000, 0x1000, 0x1100, 0x1200};
    const std::vector<uint8_t> record(8, 0);
    const std::vector<int8_t> input(20, 5);
    EXPECT_EQ(refusal(dut.run(c, record, input, 1000, 0, p, {0x1000, 0x1212})), "");
    const LayerRun fits = dut.run(c, record, input, 1000, 0, p, {0x1000, 0x1213});
    EXPECT_TRUE(LayerDut::clean(fits));
    EXPECT_EQ(fits.cycles, 62u);
}

// 小 CNN 的 7 層，三段資料輪流排在最前面與最後面：視窗剛好貼齊時，答案與週期和沒有視窗時相同；少一個位元組就擋下。
TEST(NpuCoreWindow, ExactlyFitsOrIsRefused) {
    const auto model = npu::Model::load(kModels + "/tiny_cnn.bin");
    const auto images = npu::load_test_images(kModels + "/test_inputs.bin");
    const auto recs = records();
    LayerDut dut("core_Window");
    Tensor<int8_t> input = images.images[0];
    const auto golden = model.run(input);
    for (size_t l = 0; l < 7; ++l) {
        const npu::Layer& L = model.layers()[l];
        const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, input));
        npu::LayerStats st;
        npu::run_layer_cycle(L, input, npu::NpuConfig{}, &st);
        for (const auto& order : {std::array{0, 1, 2}, {2, 0, 1}, {0, 2, 1}, {1, 2, 0}}) {
            const uint32_t size[] = {static_cast<uint32_t>(c.record_bytes), static_cast<uint32_t>(c.in_whole), static_cast<uint32_t>(c.out_bytes)};
            const uint32_t first = 0x80001003u;
            uint32_t at = first, addr[3] = {};
            for (const int k : order) {
                addr[k] = at;
                at += size[k] + (k == 2 ? 8 : 0);  // 輸出後面有 8 個位元組的記號：不在視窗裡，也不該被碰
            }
            const uint32_t last = order[2] == 2 ? at - 9 : at - 1;
            const bitexact::rtl_test::Places p{0x80000000u, addr[0], addr[1], addr[2]};
            const LayerRun fits = dut.run(c, recs[l], input.data(), 10000, 0, p, {first, last});
            ASSERT_TRUE(LayerDut::clean(fits)) << "第 " << l << " 層：" << fits.memory_error;
            ASSERT_FALSE(fits.refused) << "第 " << l << " 層：剛好貼齊";
            ASSERT_EQ(fits.out, golden[l].out.data()) << "第 " << l << " 層";
            ASSERT_EQ(fits.cycles, st.total_cycles) << "第 " << l << " 層：檢查不花時間";
            ASSERT_EQ(refusal(dut.run(c, recs[l], input.data(), 10000, 0, p, {first + 1, last})), "") << "第 " << l << " 層，頭少一個，第 " << order[0] << " 段";
            ASSERT_EQ(refusal(dut.run(c, recs[l], input.data(), 10000, 0, p, {first, last - 1})), "") << "第 " << l << " 層，尾少一個，第 " << order[2] << " 段";
        }
        input = golden[l].out;
    }
}

// 1 × 1 的池化、stride 3：8 列只用得到前 7 列，搬 56 個位元組。規格 7.2 說檢查的是整個輸入，不是搬的那幾列。
TEST(NpuCoreWindow, ChecksTheWholeInputNotJustTheRowsItMoves) {
    LayerDut dut("core_WindowRows");
    npu::Layer L;
    L.type = npu::LayerType::MaxPool;
    L.pool.stride_h = L.pool.stride_w = 3;
    L.pool.filter_h = L.pool.filter_w = 1;
    Tensor<int8_t> input(Shape{1, 8, 8, 1});
    npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, input));
    ASSERT_EQ(c.in_bytes, 56);
    ASSERT_EQ(c.in_whole, 64);
    const std::vector<uint8_t> record(static_cast<size_t>(c.record_bytes), 0);
    const bitexact::rtl_test::Places p{0, 0x100, 0x4000, 0x200};  // 輸入排在最後
    EXPECT_FALSE(dut.run(c, record, input.data(), 1000, 0, p, {0x100, 0x4000 + 63}).refused);
    EXPECT_EQ(refusal(dut.run(c, record, input.data(), 1000, 0, p, {0x100, 0x4000 + 62})), "");
    EXPECT_EQ(refusal(dut.run(c, record, input.data(), 1000, 0, p, {0x100, 0x4000 + 55})), "");
    // 換算設定的 C++ 就算把 in_whole 算小了，要搬的那一段電路還是另外查。
    c.in_whole = 1;
    EXPECT_FALSE(dut.run(c, record, input.data(), 1000, 0, p, {0x100, 0x4000 + 55}).refused);
    EXPECT_EQ(refusal(dut.run(c, record, input.data(), 1000, 0, p, {0x100, 0x4000 + 54})), "");
}

// 只用得到第一列、整張卻有 4 MB 的輸入（規格的上限 2^22）：搬 4096 個位元組，檢查的是 4 MB。
TEST(NpuCoreWindow, WholeInputUpToTheLimit) {
    LayerDut dut("core_WindowHuge");
    EXPECT_EQ(relu_layer(dut, 20), "");
    for (const int side : {1024, 1023}) {
        npu::Layer L;
        L.type = npu::LayerType::MaxPool;
        L.pool.filter_h = L.pool.filter_w = 1;
        L.pool.stride_h = L.pool.stride_w = 1024;
        const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, Tensor<int8_t>(Shape{1, side, side, 4})));
        ASSERT_EQ(c.in_bytes, side * 4);
        ASSERT_EQ(c.in_whole, side * side * 4);
        const std::vector<uint8_t> record(static_cast<size_t>(c.record_bytes), 0);
        const std::vector<int8_t> row(static_cast<size_t>(c.in_bytes), 7);
        const bitexact::rtl_test::Places p{0x80000000u, 0x80000100u, 0x80004001u, 0x80000200u};
        const uint32_t last = p.input + static_cast<uint32_t>(c.in_whole) - 1;
        const LayerRun r = dut.run(c, record, row, 5000, 0, p, {p.base, last});
        EXPECT_TRUE(LayerDut::clean(r)) << r.memory_error;
        EXPECT_FALSE(r.refused);
        EXPECT_EQ(r.out, std::vector<int8_t>(4, 7));
        EXPECT_EQ(refusal(dut.run(c, record, row, 5000, 0, p, {p.base, last - 1})), "");
    }
    EXPECT_EQ(relu_layer(dut, 20), "");
}

// 尾巴繞回位址 0：視窗全開也不行。
TEST(NpuCoreWindow, NeverWrapsAround) {
    LayerDut dut("core_WindowWrap");
    npu::Layer L;
    L.type = npu::LayerType::Relu;
    const std::vector<int8_t> input(16, 9);
    const bitexact::rtl_test::Places p{0xFFFF0000u, 0xFFFF0100u, 0xFFFFFFF0u, 0xFFFF0200u};
    for (const int n : {16, 17, 24}) {
        const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, Tensor<int8_t>(Shape{1, 1, 1, n})));
        const LayerRun r = dut.run(c, std::vector<uint8_t>(8, 0), input, 1000, 0, p);
        if (n > 16) EXPECT_EQ(refusal(r), "") << n;
        else EXPECT_TRUE(LayerDut::clean(r) && !r.refused && r.out == input) << "最後一個位元組剛好是 0xFFFFFFFF";
    }
}

// 啟動之後任何一個週期才把位址、長度與視窗換掉：該擋的照擋，該做的照做，用的都是啟動時的那一份。
TEST(NpuCoreWindow, ChangingThePinsAfterStartChangesNothing) {
    LayerDut dut("core_WindowSwap");
    npu::Layer L;
    L.type = npu::LayerType::Relu;
    const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, Tensor<int8_t>(Shape{1, 1, 1, 20})));
    const bitexact::rtl_test::Places p{0x1000, 0x1000, 0x1100, 0x1200};
    const std::vector<int8_t> input(20, 5);
    for (uint64_t when = 0; when < 62; ++when) {
        const LayerRun r = dut.run(c, std::vector<uint8_t>(8, 0), input, 1000, 0, p, {0x1000, 0x1213}, when);
        ASSERT_TRUE(LayerDut::clean(r)) << "第 " << when << " 個週期換：" << r.memory_error;
        ASSERT_FALSE(r.refused) << when;
        ASSERT_EQ(r.out, input) << when;
        ASSERT_EQ(r.cycles, 62u) << when;
        if (when < 4) {
            ASSERT_EQ(refusal(dut.run(c, std::vector<uint8_t>(8, 0), input, 1000, 0, p, {0x1000, 0x1212}, when)), "") << when;
        }
    }
}

// 擋下一層之後，狀態是乾淨的：上一層的溢位不會算到它頭上，下一層照常。
TEST(NpuCoreWindow, NothingIsLeftBehind) {
    LayerDut dut("core_WindowAfter");
    npu::Layer L;
    L.type = npu::LayerType::FullyConnected;
    L.weights = Tensor<int8_t>(Shape{1, 1, 1, 1});
    L.weights.data()[0] = 1;
    L.bias = {2147483647};
    L.conv.output_multiplier = {1 << 30};
    L.conv.output_shift = {0};
    const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, Tensor<int8_t>(Shape{1, 1, 1, 1})));
    std::vector<uint8_t> record(static_cast<size_t>(c.header_bytes), 0);
    for (uint8_t b : npu::weight_buffer(L)) record.push_back(b);
    ASSERT_TRUE(dut.run(c, record, {1}, 1000).overflow);
    EXPECT_EQ(refusal(dut.run(c, record, {1}, 1000, 0, {0, LayerDut::kRecord, LayerDut::kInput, LayerDut::kOutput}, {1, 0})), "") << "什麼都不能碰";
    EXPECT_EQ(relu_layer(dut, 20), "") << "62 個週期，和沒有發生過一樣";
    // 檢查到一半被重置：前面「伸出去」的記錄不能留到下一層。
    for (uint64_t when = 0; when <= 4; ++when) {
        dut.run(c, record, {1}, when, 0, {0, LayerDut::kRecord, LayerDut::kInput, LayerDut::kOutput}, {1, 0});
        dut.reset();
        EXPECT_EQ(relu_layer(dut, 20), "") << "第 " << when << " 個週期重置";
    }
}
}  // namespace
