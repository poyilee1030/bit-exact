// rtl/npu_core.sv：一層從外部記憶體讀進來、寫回去。輸出、每一次搬運的位址與長度、總週期都和架構模型相同。
#include <gtest/gtest.h>

#include <algorithm>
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
}  // namespace
