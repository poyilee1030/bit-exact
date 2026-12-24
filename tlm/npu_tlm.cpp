#include "npu_tlm.h"

#include "target_access.h"

namespace bitexact::tlm {

NpuTlm::NpuTlm(const sc_core::sc_module_name& name, sc_core::sc_time period, uint32_t ram_base, uint32_t ram_size,
               npu::NpuDevice::Mode mode, npu::LayerEngine* engine)
    : sc_core::sc_module(name), period_(period), npu_(dma, ram_base, ram_size, npu::NpuConfig{}, mode, engine) {
    socket.register_b_transport(this, &NpuTlm::b_transport);
    SC_HAS_PROCESS(NpuTlm);
    SC_METHOD(on_event);
    sensitive << step_;
    dont_initialize();
    SC_METHOD(drive_irq);
    sensitive << changed_;
}

void NpuTlm::b_transport(::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay) {
    sync_to_caller(delay);
    const bool was_busy = npu_.busy();
    access_device(npu_, trans);
    if (!trans.is_write()) return;
    if (!was_busy && npu_.busy())  // START：這一步就是第 1 個週期
        step_.notify(sc_core::sc_time::from_value(npu_.cycles_to_event() * period_.value() - period_.value() / 2));
    else if (was_busy && !npu_.busy())  // SOFT_RESET：正在算的層中止
        step_.cancel();
    if (npu_.irq() == irq.read()) return;
    changed_.notify();
    sc_core::wait(sc_core::SC_ZERO_TIME);  // 讓中斷線換上新值：核心的下一條指令就要看得到
}

void NpuTlm::on_event() {
    npu_.run_to_event();  // 做完：DMA 寫出結果
    if (npu_.busy()) step_.notify(sc_core::sc_time::from_value(npu_.cycles_to_event() * period_.value()));  // RTL：下一個時脈
    else changed_.notify();
}

}  // namespace bitexact::tlm
