// RtlEngine（src/npu/rtl_engine.cpp）：一次跑一層，輸出、累加器、每一項統計都和架構模型相同。
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>

#include "bitexact/npu/mac_array.h"
#include "bitexact/npu/model.h"
#include "bitexact/npu/regs.h"
#include "bitexact/bus.h"
#include "bitexact/npu/device.h"
#include "bitexact/npu/rtl_engine.h"

namespace {
namespace npu = bitexact::npu;
using npu::Shape;
using npu::Tensor;

const std::string kModels = BITEXACT_MODEL_DIR;

TEST(RtlEngine, SameOutputsAndStatsAsTheCycleModel) {
    const auto model = npu::Model::load(kModels + "/tiny_cnn.bin");
    const auto images = npu::load_test_images(kModels + "/test_inputs.bin");
    npu::RtlEngine rtl;
    for (size_t n = 0; n < 5; ++n) {
        std::vector<npu::LayerStats> ws, gs;
        const auto want = npu::run_model_cycle(model, images.images[n], {}, &ws);
        const auto got = rtl.run_model(model, images.images[n], {}, &gs);
        ASSERT_EQ(got.size(), want.size());
        for (size_t l = 0; l < got.size(); ++l) {
            ASSERT_EQ(got[l].out.data(), want[l].out.data()) << "影像 " << n << " 第 " << l << " 層";
            ASSERT_EQ(got[l].acc.has_value(), want[l].acc.has_value());
            if (got[l].acc) {
                ASSERT_EQ(got[l].acc->data(), want[l].acc->data()) << "影像 " << n << " 第 " << l << " 層的累加器";
            }
            EXPECT_EQ(gs[l].compute_cycles, ws[l].compute_cycles) << l;
            EXPECT_EQ(gs[l].transfer_cycles, ws[l].transfer_cycles) << l;
            EXPECT_EQ(gs[l].wait_cycles, ws[l].wait_cycles) << l;
            EXPECT_EQ(gs[l].total_cycles, ws[l].total_cycles) << l;
            EXPECT_EQ(gs[l].ext_bytes, ws[l].ext_bytes) << l;
            EXPECT_EQ(gs[l].useful_macs, ws[l].useful_macs) << l;
            EXPECT_EQ(gs[l].tiles, 1u) << l;
        }
    }
}

npu::Layer one_weight(int32_t bias) {
    npu::Layer L;
    L.type = npu::LayerType::FullyConnected;
    L.weights = Tensor<int8_t>(Shape{1, 1, 1, 1});
    L.weights.data()[0] = 1;
    L.bias = {bias};
    L.conv.output_multiplier = {1 << 30};
    L.conv.output_shift = {0};
    return L;
}

TEST(RtlEngine, OverflowThrowsAndTheNextLayerIsFine) {
    npu::RtlEngine rtl;
    Tensor<int8_t> in(Shape{1, 1, 1, 1});
    in.data()[0] = 1;
    EXPECT_THROW(rtl.run_layer(one_weight(2147483647), in, {}), std::overflow_error);
    const auto out = rtl.run_layer(one_weight(2147483646), in, {});
    EXPECT_EQ(out.acc->data()[0], 2147483647);
}

// 要切塊的層明確拒絕，不算出錯的答案；別的硬體參數也不收。
TEST(RtlEngine, RejectsWhatTheHardwareCannotDo) {
    const auto model = npu::Model::load(kModels + "/tiny_cnn.bin");
    const auto images = npu::load_test_images(kModels + "/test_inputs.bin");
    npu::RtlEngine rtl;
    npu::NpuConfig small;
    small.obuf = 256;
    try {
        rtl.run_model(model, images.images[0], small);
        FAIL() << "沒有拒絕";
    } catch (const npu::NpuError& e) {
        EXPECT_EQ(e.code, NPU_ERR_TOO_LARGE);
        EXPECT_NE(std::string(e.what()).find("第 0 層"), std::string::npos) << e.what();
    }
    npu::NpuConfig other;
    other.n = 4;
    EXPECT_THROW(rtl.run_model(model, images.images[0], other), std::invalid_argument);
    npu::NpuConfig large;
    large.ibuf = 16384;
    EXPECT_THROW(rtl.run_model(model, images.images[0], large), std::invalid_argument);
}

// 裝置回報的硬體（CONFIG）要和真的那一塊相同：不同時建立就失敗，不能算出錯的答案還說 DONE。
TEST(RtlEngine, TheDeviceRejectsOtherHardware) {
    bitexact::SystemBus bus;
    npu::RtlEngine rtl;
    npu::NpuConfig large, small;
    large.ibuf = large.obuf = 16384;
    small.n = 4;
    EXPECT_THROW(npu::NpuDevice(bus, 0x80000000u, 0x1000, large, npu::NpuDevice::Mode::Rtl, &rtl), std::invalid_argument);
    EXPECT_THROW(npu::NpuDevice(bus, 0x80000000u, 0x1000, small, npu::NpuDevice::Mode::Rtl, &rtl), std::invalid_argument);
    EXPECT_NO_THROW(npu::NpuDevice(bus, 0x80000000u, 0x1000, npu::NpuConfig{}, npu::NpuDevice::Mode::Rtl, &rtl));
}

// 視窗的值真的接到了電路：直接叫引擎，沒有 NpuDevice 的任何檢查。記憶體一次都沒有被叫到。
TEST(RtlEngine, TheCircuitRefusesByItself) {
    npu::Layer L;
    L.type = npu::LayerType::Relu;
    const npu::LayerConfig c = npu::layer_config(L, npu::layer_geometry(L, Tensor<int8_t>(Shape{1, 1, 1, 20})));
    npu::RtlEngine rtl;
    const auto run = [&](const npu::DmaWindow& w) {
        int cycles = 1, calls = 0;
        rtl.start(c, 0x1000, 0x2000, 0x3000, w);
        while (!rtl.tick([&](uint32_t, bool, uint8_t&) { return ++calls > 0; })) ++cycles;
        return std::pair{cycles, calls};
    };
    EXPECT_EQ(run({0x1000, 0x3000 + 19}), (std::pair{63, 8 + 20 + 20}));
    EXPECT_FALSE(rtl.refused());
    EXPECT_EQ(run({0x1001, 0x3000 + 19}), (std::pair{4, 0}));
    EXPECT_TRUE(rtl.refused());
    EXPECT_FALSE(rtl.overflow() || rtl.memory_fault());
    EXPECT_EQ(run({0x1000, 0x3000 + 18}), (std::pair{4, 0}));
    EXPECT_TRUE(rtl.refused());
    EXPECT_EQ(run({}), (std::pair{63, 48}));
    EXPECT_FALSE(rtl.refused()) << "上一層被擋，不影響這一層";
}

TEST(RtlEngine, RecordsOneLayerAsAWave) {
    const auto model = npu::Model::load(kModels + "/tiny_cnn.bin");
    const auto images = npu::load_test_images(kModels + "/test_inputs.bin");
    npu::RtlEngine rtl;
    const auto file = std::filesystem::temp_directory_path() / "bitexact_rtl_engine_test.fst";
    std::filesystem::remove(file);
    const auto out = rtl.run_model(model, images.images[0], {}, nullptr, file.string(), 3);
    EXPECT_EQ(out.back().out.data(), model.run(images.images[0]).back().out.data()) << "錄波形不影響結果";
    ASSERT_TRUE(std::filesystem::exists(file));
    EXPECT_GT(std::filesystem::file_size(file), 1000u);
    std::filesystem::remove(file);
    EXPECT_THROW(rtl.run_model(model, images.images[0], {}, nullptr, "/no/such/dir/x.fst", 0), std::runtime_error);
}
}  // namespace
