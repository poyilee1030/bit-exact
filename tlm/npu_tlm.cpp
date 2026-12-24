#include "npu_tlm.h"

#include <algorithm>
#include <vector>

#include "target_access.h"

namespace bitexact::tlm {

NpuTlm::NpuTlm(const sc_core::sc_module_name& name, sc_core::sc_time period, uint32_t ram_base, uint32_t ram_size,
               npu::NpuDevice::Mode mode, npu::LayerEngine* engine, uint32_t burst_bytes)
    : sc_core::sc_module(name), period_(period), npu_(dma, ram_base, ram_size, npu::NpuConfig{}, mode, engine), burst_bytes_(burst_bytes) {
    socket.register_b_transport(this, &NpuTlm::b_transport);
    SC_HAS_PROCESS(NpuTlm);
    if (burst_bytes_) {
        SC_THREAD(play);
        set_stack_size(1u << 20);
    }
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
    if (!was_busy && npu_.busy()) {  // START：這一步就是第 1 個週期
        ++job_;
        start_ = sc_core::sc_time_stamp().value() / period_.value();
        // 做完的時刻現在就知道（不模擬匯流排，或是啟動檢查出錯、一次都不用搬）：排好就不用管了。
        if (!burst_bytes_ || npu_.phases().empty())
            step_.notify(sc_core::sc_time::from_value(npu_.cycles_to_event() * period_.value() - period_.value() / 2));
        else
            job_changed_.notify();
    } else if (was_busy && !npu_.busy()) {  // SOFT_RESET：正在算的層中止
        ++job_;
        step_.cancel();
        job_changed_.notify();
    }
    if (npu_.irq() == irq.read()) return;
    changed_.notify();
    sc_core::wait(sc_core::SC_ZERO_TIME);  // 讓中斷線換上新值：核心的下一條指令就要看得到
}

void NpuTlm::on_event() {
    npu_.run_to_event();  // 做完：DMA 寫出結果
    if (npu_.busy()) step_.notify(sc_core::sc_time::from_value(npu_.cycles_to_event() * period_.value()));  // RTL：下一個時脈
    else changed_.notify();
}

// 等到第 cycle 個週期開始；這一層中途被重設就提早回來，回傳 false。
bool NpuTlm::wait_until(uint64_t cycle, uint64_t job) {
    const sc_core::sc_time at = sc_core::sc_time::from_value(cycle * period_.value());
    while (job == job_ && sc_core::sc_time_stamp() < at) wait(at - sc_core::sc_time_stamp(), job_changed_);
    return job == job_;
}

// 照順序：用不到匯流排的時間 → 一筆一筆搬。回傳做完的那個週期（不含）；中途被重設回傳 0。
uint64_t NpuTlm::play_phases(uint64_t job) {
    const std::vector<npu::BusPhase> phases = npu_.phases();
    uint64_t cycle = start_;
    for (const npu::BusPhase& p : phases) {
        cycle += p.idle;
        // 上一次啟動留下的那一筆拖到現在才做完的話，從下一個週期的開頭開始。
        if (const uint64_t now = sc_core::sc_time_stamp().value(); now > cycle * period_.value()) cycle = now / period_.value() + 1;
        for (uint64_t left = p.bytes; left > 0;) {
            if (!wait_until(cycle, job)) return 0;
            const auto n = static_cast<uint32_t>(std::min<uint64_t>(left, burst_bytes_));
            dma.occupy(n);  // 送出去就收不回來：這時被重設，這一筆還是會做完
            left -= n;
            cycle = sc_core::sc_time_stamp().value() / period_.value() + 1;
        }
    }
    return job == job_ ? cycle : 0;
}

void NpuTlm::play() {
    uint64_t played = 0;
    while (true) {
        while (played == job_) wait(job_changed_);
        played = job_;
        if (!npu_.busy() || npu_.phases().empty()) continue;
        // 最後一筆的回應在它的最後一個週期裡，所以這時還在第 end 個週期之前。
        const uint64_t end = play_phases(played);
        if (end == 0) continue;
        npu_.finish(end - start_);
        changed_.notify();
    }
}

}  // namespace bitexact::tlm
