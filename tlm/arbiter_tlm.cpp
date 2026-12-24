#include "arbiter_tlm.h"

#include <algorithm>

#include "bus_port.h"

namespace bitexact::tlm {

ArbiterTlm::ArbiterTlm(const sc_core::sc_module_name& name, sc_core::sc_time period, BusPolicy policy, uint32_t width)
    : sc_core::sc_module(name), period_(period), policy_(policy), width_(width) {
    in.register_b_transport(this, &ArbiterTlm::b_transport);
    in.register_nb_transport_fw(this, &ArbiterTlm::nb_transport_fw);
    SC_HAS_PROCESS(ArbiterTlm);
    SC_THREAD(run);
    set_stack_size(1u << 20);
}

::tlm::tlm_sync_enum ArbiterTlm::nb_transport_fw(int id, ::tlm::tlm_generic_payload& trans, ::tlm::tlm_phase& phase,
                                                 sc_core::sc_time&) {
    require(phase == ::tlm::BEGIN_REQ, "ArbiterTlm：這裡只收 BEGIN_REQ（END_RESP 用回傳值回答）");
    Slot& s = slots_.at(static_cast<size_t>(id));
    require(!s.waiting, "ArbiterTlm：同一個 master 上一筆還沒做完");
    trans.acquire();  // 從現在到 END_RESP，封包不能被回收
    s.waiting = &trans;
    s.since = cycle();
    requested_.notify();
    return ::tlm::TLM_ACCEPTED;
}

// 下一個服務誰；沒有人在等就是 −1。
int ArbiterTlm::pick() {
    const int n = static_cast<int>(slots_.size());
    const int first = policy_ == BusPolicy::RoundRobin ? last_ + 1 : 0;
    for (int k = 0; k < n; ++k)
        if (const int id = (first + k) % n; slots_[static_cast<size_t>(id)].waiting) return id;
    return -1;
}

void ArbiterTlm::run() {
    const uint64_t t = period_.value(), quarter = t / 4;
    while (true) {
        if (pick() < 0) wait(requested_);
        // 走到（這個或下一個）週期的 1/4。
        const uint64_t at = sc_core::sc_time_stamp().value() % t;
        wait(sc_core::sc_time::from_value(at <= quarter ? quarter - at : t - at + quarter));
        serve(pick());
    }
}

void ArbiterTlm::serve(int id) {
    Slot& s = slots_[static_cast<size_t>(id)];
    ::tlm::tlm_generic_payload& trans = *s.waiting;
    s.waiting = nullptr;
    last_ = id;
    const uint64_t cycles = std::max<uint64_t>(1, (uint64_t{trans.get_data_length()} + width_ - 1) / width_);
    const uint64_t waited = cycle() - s.since;
    ++s.stats.count;
    s.stats.busy += cycles;
    s.stats.wait += waited;
    s.stats.max_wait = std::max(s.stats.max_wait, waited);

    ::tlm::tlm_phase phase = ::tlm::END_REQ;
    sc_core::sc_time zero = sc_core::SC_ZERO_TIME;
    in[id]->nb_transport_bw(trans, phase, zero);
    // 內容在這時候讀寫。TLM_IGNORE_COMMAND 只佔時間。
    if (trans.get_command() == ::tlm::TLM_IGNORE_COMMAND) trans.set_response_status(::tlm::TLM_OK_RESPONSE);
    else out->b_transport(trans, zero);
    wait(sc_core::sc_time::from_value(cycles * period_.value() - 2 * (period_.value() / 4)));

    phase = ::tlm::BEGIN_RESP;
    zero = sc_core::SC_ZERO_TIME;
    const ::tlm::tlm_sync_enum r = in[id]->nb_transport_bw(trans, phase, zero);
    require(r == ::tlm::TLM_UPDATED && phase == ::tlm::END_RESP, "ArbiterTlm：BEGIN_RESP 沒有回答 END_RESP");
    trans.release();
}

}  // namespace bitexact::tlm
