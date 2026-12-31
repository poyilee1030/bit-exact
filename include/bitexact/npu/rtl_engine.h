// RTL 的 NPU（rtl/npu_core.sv，由 Verilator 編成 C++）包成和架構模型一樣好用的樣子（Step 26）。
//
// 兩種用法：
//   NpuDevice 一個週期呼叫一次 tick()，DMA 真的在那個週期讀寫 RAM（bitexact run --npu-model=rtl）；
//   run_layer() 一次跑完一層，和 run_layer_cycle() 一樣拿輸出、累加器、統計（bitexact npu-run --npu-model=rtl）。
// 和架構模型唯一的差別：RTL 不切塊，整層放不進緩衝區就丟 NpuError（NPU_ERR_TOO_LARGE）。
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "bitexact/npu/layer_engine.h"
#include "bitexact/npu/mac_array.h"
#include "bitexact/npu/model.h"

namespace bitexact::npu {

class RtlEngine : public LayerEngine {
  public:
    RtlEngine();
    ~RtlEngine() override;
    RtlEngine(const RtlEngine&) = delete;
    RtlEngine& operator=(const RtlEngine&) = delete;

    void check(const NpuConfig& cfg) const override;
    void start(const LayerConfig& config, uint32_t record_addr, uint32_t in_addr, uint32_t out_addr, const DmaWindow& window) override;
    bool tick(const ByteAccess& mem) override;
    bool overflow() const override;
    bool refused() const override;
    bool memory_fault() const override;
    void reset() override;

    // 一層。wave 不是空的時，把這一層錄成 FST 波形（檔案開不起來丟 std::runtime_error）。
    // 累加器超出 int32 丟 std::overflow_error，和架構模型相同。
    LayerOutput run_layer(const Layer& layer, const Tensor<int8_t>& input, const NpuConfig& cfg, LayerStats* stats = nullptr,
                          const std::string& wave = "");
    // 整個模型，一張影像；wave_layer 那一層錄成波形。
    std::vector<LayerOutput> run_model(const Model& model, const Tensor<int8_t>& input, const NpuConfig& cfg,
                                       std::vector<LayerStats>* stats = nullptr, const std::string& wave = "", int wave_layer = -1);

  private:
    struct Impl;  // Verilator 的型別留在 .cpp 裡：用這個標頭的人不需要 Verilator
    std::unique_ptr<Impl> impl_;
};

}  // namespace bitexact::npu
