#include "cpu_tlm.h"

#include <algorithm>

namespace bitexact::tlm {

CpuTlm::CpuTlm(const sc_core::sc_module_name& name, sc_core::sc_time period, const ClintTlm& clint)
    : sc_core::sc_module(name), period_(period), clint_(clint) {
    SC_HAS_PROCESS(CpuTlm);
    SC_THREAD(run);
    set_stack_size(1u << 20);  // 預設的堆疊放不下 sanitizer 建置的 printf
    SC_METHOD(on_external);
    sensitive << external_irq.pos();
    dont_initialize();
    SC_METHOD(on_timer);
    sensitive << timer_irq.pos();
    dont_initialize();
}

void CpuTlm::configure(uint32_t entry, const ToHost& tohost, uint64_t max_steps, std::FILE* trace) {
    hart_.set_pc(entry);
    tohost_ = &tohost;
    max_steps_ = max_steps;
    trace_ = trace;
}

void CpuTlm::sample_irqs() {
    hart_.set_interrupts((external_irq.read() ? mip::kMeip : 0) | (software_irq.read() ? mip::kMsip : 0) |
                         (timer_irq.read() ? mip::kMtip : 0));
}

void CpuTlm::run() {
    wait(sc_core::SC_ZERO_TIME);  // 讓裝置先把中斷線擺到開機的樣子
    keeper_.reset();
    sample_irqs();
    uint64_t cycle = 0;         // 目前這一步在第幾個週期（mtime 從它算）
    uint64_t seen = sc_core::sc_delta_count();
    while (!tohost_->done() && log_.steps() < max_steps_) {
        hart_.csrs().set_time(cycle + clint_.mtime_offset());
        const uint32_t pc = hart_.pc();
        bus.local_time = keeper_.get_local_time();
        const StepResult s = hart_.step();
        log_.record(pc, s, hart_.last_commit(), trace_);
        if (s.trapped && (s.cause & cause::kInterrupt)) record_latency(s.cause);
        keeper_.set(bus.local_time);  // 交易花掉的時間；裝置要求對時的話，它已經等過，local_time 是 0
        // 走到這個週期結束。經過仲裁的存取已經等過了：那幾個週期算在這一步裡。
        keeper_.inc(period_ - sc_core::sc_time::from_value(sc_core::sc_time_stamp().value() % period_.value()));
        if (s.waiting) sleep();
        else if (keeper_.need_sync()) keeper_.sync();
        cycle = keeper_.get_current_time().value() / period_.value();
        // 沒有讓出過 CPU，訊號就不可能變：省下三次讀取。
        if (const uint64_t now = sc_core::sc_delta_count(); now != seen) {
            seen = now;
            sample_irqs();
        }
    }
    sc_core::sc_stop();
}

// 停在 wfi：對時；還是沒有待決的，就直接睡到有一條線改變（或步數用完），中間的時間一次跳過。
void CpuTlm::sleep() {
    keeper_.sync();
    sample_irqs();
    const CsrFile& csrs = hart_.csrs();
    if ((csrs.mie() & csrs.mip()) != 0 || log_.steps() >= max_steps_) return;
    constexpr uint64_t kLongest = uint64_t{1} << 40;  // 一次最多睡這麼久，免得 sc_time 溢位；沒醒就再睡
    const sc_core::sc_time from = sc_core::sc_time_stamp();
    const uint64_t budget = std::min(max_steps_ - log_.steps(), kLongest);
    wait(sc_core::sc_time::from_value(budget * period_.value()),
         external_irq.value_changed_event() | timer_irq.value_changed_event() | software_irq.value_changed_event());
    // 線在週期中間改變；核心從下一個週期的開頭接著走。
    if (const uint64_t rest = (sc_core::sc_time_stamp() - from).value() % period_.value(); rest != 0)
        wait(period_ - sc_core::sc_time::from_value(rest));
    keeper_.reset();
    log_.skip_waiting((sc_core::sc_time_stamp() - from).value() / period_.value());
}

void CpuTlm::record_latency(uint32_t cause) {
    if (cause != cause::kMachineExternalInterrupt && cause != cause::kMachineTimerInterrupt) return;
    std::optional<sc_core::sc_time>& since = cause == cause::kMachineExternalInterrupt ? external_since_ : timer_since_;
    if (!since) return;
    const sc_core::sc_time now = sc_core::sc_time_stamp() + bus.local_time;
    const uint64_t steps = now <= *since ? 0 : (now - *since).value() / period_.value();
    since.reset();
    ++latency_.count;
    latency_.total += steps;
    latency_.max = std::max(latency_.max, steps);
}

}  // namespace bitexact::tlm
