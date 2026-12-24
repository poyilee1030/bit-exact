#include "platform.h"

#include <tlm_utils/tlm_quantumkeeper.h>

#include "bitexact/npu/regs.h"

namespace bitexact::tlm {

namespace {
// 一步（核心的一條指令、NPU 的一個週期、mtime 加 1）的時間。數字本身不重要，重要的是三邊相同。
sc_core::sc_time period() { return sc_core::sc_time(10, sc_core::SC_NS); }
constexpr uint32_t kBurstBeats = 16;  // DMA 一筆最多佔用幾個週期（docs/bus-spec.md 第 2 節）
}  // namespace

Platform::Platform(const sc_core::sc_module_name& name, const ElfImage& image, const Config& cfg)
    : sc_core::sc_module(name), ram_(cfg.ram_size), console_(cfg.console), ram_parts_(load_image(image, System::kRamBase, ram_, tohost_)),
      entry_(image.entry), clint_("clint", period()),
      npu_("npu", period(), System::kRamBase, cfg.ram_size, cfg.npu_mode, cfg.npu_engine,
                                 cfg.arbitrate ? cfg.bus_width * kBurstBeats : 0), cpu_("cpu", period(), clint_) {
    tlm_utils::tlm_quantumkeeper::set_global_quantum(sc_core::sc_time::from_value(cfg.quantum * period().value()));
    if (cfg.arbitrate) {  // master → 仲裁 → 查位址表；先接的優先
        require(cfg.quantum == 1 && cfg.npu_mode == npu::NpuDevice::Mode::Cycle, "Platform：arbitrate 要 quantum = 1、架構模型");
        arbiter_ = std::make_unique<ArbiterTlm>("arbiter", period(), cfg.policy, cfg.bus_width);
        cpu_.bus.socket.bind(arbiter_->in);
        npu_.dma.socket.bind(arbiter_->in);
        arbiter_->out.bind(bus_.in);
        cpu_.bus.arbitrated = true;
    } else {
        cpu_.bus.socket.bind(bus_.in);
        npu_.dma.socket.bind(bus_.in);  // 匯流排的第二個 master
    }
    attach("console", System::kConsoleBase, console_);
    if (ram_parts_.low) attach("ram_low", System::kRamBase, *ram_parts_.low);
    attach("tohost", ram_parts_.tohost_base, tohost_);
    if (ram_parts_.high) attach("ram_high", ram_parts_.high_base(), *ram_parts_.high);
    bus_.map(System::kNpuBase, NPU_SIZE, npu_.socket);
    bus_.map(System::kClintBase, Clint{}.size(), clint_.socket);
    npu_.irq.bind(external_irq_), cpu_.external_irq.bind(external_irq_);
    clint_.timer_irq.bind(timer_irq_), cpu_.timer_irq.bind(timer_irq_);
    clint_.software_irq.bind(software_irq_), cpu_.software_irq.bind(software_irq_);
}

uint64_t Platform::cycles() const { return sc_core::sc_time_stamp().value() / period().value(); }

void Platform::attach(const char* name, uint32_t base, Device& dev) {
    devices_.push_back(std::make_unique<DeviceTlm>(name, dev));
    bus_.map(base, dev.size(), devices_.back()->socket);
}

RunResult Platform::run(uint64_t max_steps, std::FILE* trace) {
    cpu_.configure(entry_, tohost_, max_steps, trace);
    // sc_stop() 預設會在 stdout 印一行「Simulation stopped by user」（種類是 /OSCI/SystemC），混進程式的輸出。
    sc_core::sc_report_handler::set_actions("/OSCI/SystemC", sc_core::SC_INFO, sc_core::SC_DO_NOTHING);
    sc_core::sc_start();
    return cpu_.result();
}

}  // namespace bitexact::tlm
