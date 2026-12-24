// tlm/platform.h — TLM 平台（Step 40）：核心、匯流排、RAM、console、tohost，位址和 System 相同。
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
#include "cpu_tlm.h"
#include "device_tlm.h"

namespace bitexact::tlm {

class Platform : public sc_core::sc_module {
  public:
    // 模組要在模擬開始之前全部建好，RAM 切成幾塊由 tohost 的位址決定，所以建構時就要 ELF。
    // 放不下、沒有 tohost：丟 ElfError。console：程式印的字寫到哪裡。
    Platform(const sc_core::sc_module_name& name, const ElfImage& image, std::FILE* console, uint32_t ram_size = 16u << 20);

    // 一個行程只能跑一次（SystemC 只有一個排程器）。
    RunResult run(uint64_t max_steps, std::FILE* trace = nullptr);
    Hart& hart() { return cpu_.hart(); }

  private:
    void attach(const char* name, uint32_t base, Device& dev);

    Ram ram_;
    ToHost tohost_;
    Console console_;
    LoadedImage ram_parts_;
    uint32_t entry_;
    CpuTlm cpu_;
    BusTlm bus_{"bus"};
    std::vector<std::unique_ptr<DeviceTlm>> devices_;
};

}  // namespace bitexact::tlm
