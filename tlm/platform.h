// tlm/platform.h — TLM 平台（Step 40、41）：核心、匯流排、RAM、console、tohost、NPU、CLINT，位址和 System 相同。
#pragma once

#include <systemc>

#include <cstdint>
#include <cstdio>
#include <memory>

#include "bitexact/console.h"
#include "bitexact/elf.h"
#include "bitexact/ram.h"
#include "bitexact/system.h"
#include "bitexact/tohost.h"
#include "bus_tlm.h"
#include "clint_tlm.h"
#include "cpu_tlm.h"
#include "device_tlm.h"
#include "npu_tlm.h"

namespace bitexact::tlm {

class Platform : public sc_core::sc_module {
  public:
    struct Config {
        std::FILE* console = nullptr;  // 程式印的字寫到哪裡
        uint32_t ram_size = 16u << 20;
        npu::NpuDevice::Mode npu_mode = npu::NpuDevice::Mode::Cycle;
        npu::LayerEngine* npu_engine = nullptr;  // Mode::Rtl 才要
        uint64_t quantum = 1;                    // 核心每走幾步對時一次；1 = 每一步
    };
    // 模組要在模擬開始之前全部建好，RAM 切成幾塊由 tohost 的位址決定，所以建構時就要 ELF。
    // 放不下、沒有 tohost：丟 ElfError。
    Platform(const sc_core::sc_module_name& name, const ElfImage& image, const Config& cfg);

    // 一個行程只能跑一次（SystemC 只有一個排程器）。
    RunResult run(uint64_t max_steps, std::FILE* trace = nullptr);
    Hart& hart() { return cpu_.hart(); }
    const IrqLatency& irq_latency() const { return cpu_.irq_latency(); }

  private:
    void attach(const char* name, uint32_t base, Device& dev);

    Ram ram_;
    ToHost tohost_;
    Console console_;
    LoadedImage ram_parts_;
    uint32_t entry_;
    sc_core::sc_signal<bool> external_irq_{"external_irq"}, timer_irq_{"timer_irq"}, software_irq_{"software_irq"};
    BusTlm bus_{"bus"};
    ClintTlm clint_;
    NpuTlm npu_;
    CpuTlm cpu_;
    std::vector<std::unique_ptr<DeviceTlm>> devices_;
};

}  // namespace bitexact::tlm
