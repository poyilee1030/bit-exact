// 一台最小的機器：RAM、tohost、console、NPU、一個 Hart，接在同一條匯流排上；載入 ELF、跑到 tohost 有結果。
// 核心每走一步，NPU 前進一個週期（docs/npu-spec.md 第 10 節）。
//
// 記憶體配置照 riscv-tests 的 link.ld：RAM 從 0x80000000 開始。tohost 在 RAM 的中間
// （ELF 的 .tohost 段），所以 RAM 被切成 tohost 前後兩個視窗，中間的 8 個位元組交給 ToHost 裝置。
#pragma once

#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>

#include "bitexact/bus.h"
#include "bitexact/clint.h"
#include "bitexact/console.h"
#include "bitexact/elf.h"
#include "bitexact/hart.h"
#include "bitexact/pipeline.h"
#include "bitexact/npu/device.h"
#include "bitexact/ram.h"
#include "bitexact/tohost.h"

namespace bitexact {

struct RunResult {
    enum class Outcome : uint8_t { Passed, Failed, Unsupported, Timeout };
    Outcome outcome = Outcome::Timeout;
    uint32_t test_number = 0;   // Failed 時：tohost 回報的項目編號
    uint32_t tohost_value = 0;  // tohost 收到的值
    uint64_t steps = 0;         // 跑了幾步（含發生例外的那幾步）
    // first_trap／last_trap 只記例外（Step 18 起中斷另外數）：中斷是正常的事，不該蓋掉真正出錯的那一次。
    // 第一次 trap：程式在設定 mtvec 之前出事時，之後的 trap 會蓋掉 mcause，所以另外記下第一次的。
    std::optional<StepResult> first_trap;
    uint32_t first_trap_pc = 0;
    // 最後一次 trap：程式自己的 mtvec 設好之後才出的事（例如 riscv-tests 開機時的 CSR 試探之後）。
    std::optional<StepResult> last_trap;
    uint32_t last_trap_pc = 0;
    uint64_t interrupts = 0;  // 進了幾次中斷（mcause 的最高位元是 1；Step 18）
    uint64_t waiting = 0;     // steps 裡有幾步停在 wfi（Step 35）
    bool ended_waiting = false;  // 跑滿步數時還停在 wfi：多半是等不到中斷
};

class System {
  public:
    static constexpr uint32_t kRamBase = 0x80000000u;
    static constexpr uint32_t kConsoleBase = 0x10000000u;
    static constexpr uint32_t kClintBase = 0x02000000u;  // 和 Spike 相同
    static constexpr uint32_t kNpuBase = 0x10010000u;  // docs/npu-spec.md 第 6 節（regs.h 的 NPU_BASE_ADDR）
    explicit System(uint32_t ram_size = 16u << 20, std::FILE* console = nullptr,
                    npu::NpuDevice::Mode npu_mode = npu::NpuDevice::Mode::Cycle,
                    npu::LayerEngine* npu_engine = nullptr);  // Mode::Rtl 才要（Step 26）
    ~System();
    System(const System&) = delete;
    System& operator=(const System&) = delete;

    // 把段放進 RAM、把 PC 設成入口、把 ToHost 接在 tohost 的位址。
    // 段超出 RAM、沒有 tohost 符號、tohost 不在 RAM 裡時丟 ElfError。只能呼叫一次。
    void load(const ElfImage& image);

    // 一直跑到 tohost 有結果，或跑滿 max_steps 步。
    // trace 不是 nullptr 時，每條退休的指令寫一行逐指令紀錄（trace.h 的格式）。
    // pipeline 不是空的時，每一步也餵給管線的週期模型（pipeline.h）；它只看，不影響執行。
    RunResult run(uint64_t max_steps, std::FILE* trace = nullptr, PipelineModel* pipeline = nullptr);

    Hart& hart() { return hart_; }
    SystemBus& bus() { return bus_; }
    npu::NpuDevice& npu() { return npu_; }
    Clint& clint() { return clint_; }

  private:
    void sample_devices();
    class RamView;  // RAM 的一段視窗（定義在 system.cpp）
    Ram ram_;
    ToHost tohost_;
    Console console_;
    Clint clint_;
    std::unique_ptr<RamView> low_, high_;
    SystemBus bus_;
    npu::NpuDevice npu_;  // 它的 DMA 經 bus_ 讀寫 RAM（匯流排的第二個 master）
    Hart hart_;
    bool loaded_ = false;
};

}  // namespace bitexact
