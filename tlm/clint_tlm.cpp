#include "clint_tlm.h"

#include <algorithm>

#include "target_access.h"

namespace bitexact::tlm {

namespace {
// 一次最多排這麼遠（mtimecmp 常被設成最大，當作「關掉」）：sc_time 是 64 位元，再遠會溢位。到了再排一次。
constexpr uint64_t kFarthest = uint64_t{1} << 40;
}  // namespace

ClintTlm::ClintTlm(const sc_core::sc_module_name& name, sc_core::sc_time period) : sc_core::sc_module(name), period_(period) {
    socket.register_b_transport(this, &ClintTlm::b_transport);
    SC_HAS_PROCESS(ClintTlm);
    SC_METHOD(update);  // 一開始就跑一次：mtimecmp 從 0 開始，所以 MTIP 是 1
    sensitive << changed_;
}

void ClintTlm::b_transport(::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay) {
    sync_to_caller(delay);
    const uint64_t cycle = sc_core::sc_time_stamp().value() / period_.value();
    clint_.set_mtime(cycle + offset_);
    access_device(clint_, trans);
    offset_ = clint_.mtime() - cycle;  // 寫的是 mtime 的話，從這裡接著數
    if (!trans.is_write()) return;
    changed_.notify();
    sc_core::wait(sc_core::SC_ZERO_TIME);  // 讓中斷線換上新值：核心的下一條指令就要看得到
}

// 核心下一步開始時，兩條線應該是什麼；計時器還沒到的話，排好到的那一刻。
void ClintTlm::update() {
    const uint64_t next_cycle = sc_core::sc_time_stamp().value() / period_.value() + 1;
    const uint64_t cmp = clint_.mtimecmp();
    const uint64_t mtime = next_cycle + offset_;
    software_irq.write(clint_.software_irq());
    timer_irq.write(mtime >= cmp);
    changed_.cancel();
    if (mtime < cmp) {
        // 第 (next_cycle + cmp − mtime) 步要看得到，所以在它的半個週期之前。
        const uint64_t at = (next_cycle + std::min(cmp - mtime, kFarthest)) * period_.value() - period_.value() / 2;
        changed_.notify(sc_core::sc_time::from_value(at) - sc_core::sc_time_stamp());
    }
}

}  // namespace bitexact::tlm
