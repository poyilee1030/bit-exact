#include "platform.h"

namespace bitexact::tlm {

Platform::Platform(const sc_core::sc_module_name& name, const ElfImage& image, std::FILE* console, uint32_t ram_size)
    : sc_core::sc_module(name), ram_(ram_size), console_(console), ram_parts_(load_image(image, System::kRamBase, ram_, tohost_)),
      entry_(image.entry), cpu_("cpu", sc_core::sc_time(10, sc_core::SC_NS)) {
    cpu_.bus.socket.bind(bus_.in);
    attach("console", System::kConsoleBase, console_);
    if (ram_parts_.low) attach("ram_low", System::kRamBase, *ram_parts_.low);
    attach("tohost", ram_parts_.tohost_base, tohost_);
    if (ram_parts_.high) attach("ram_high", ram_parts_.high_base(), *ram_parts_.high);
}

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
