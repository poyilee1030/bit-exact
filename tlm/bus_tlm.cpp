#include "bus_tlm.h"

#include <stdexcept>

namespace bitexact::tlm {

BusTlm::BusTlm(const sc_core::sc_module_name& name, sc_core::sc_time latency) : sc_core::sc_module(name), latency_(latency) {
    in.register_b_transport(this, &BusTlm::b_transport);
}

void BusTlm::map(uint32_t base, uint32_t size, ::tlm::tlm_target_socket<>& device) {
    const Region r{base, uint64_t{base} + size};
    if (size == 0 || r.end > (uint64_t{1} << 32)) throw std::invalid_argument("BusTlm::map: 大小是 0，或超出 32 位元位址空間");
    for (const Region& o : regions_)
        if (r.base < o.end && o.base < r.end) throw std::invalid_argument("BusTlm::map: 和已經放好的裝置重疊");
    regions_.push_back(r);
    out.bind(device);
}

void BusTlm::b_transport(int, ::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay) {
    const uint64_t addr = trans.get_address();
    delay += latency_;
    for (size_t i = 0; i < regions_.size(); ++i) {
        const Region& r = regions_[i];
        // 用減的：位址是 64 位元，加上長度可能繞回 0。
        if (addr < r.base || addr >= r.end || trans.get_data_length() > r.end - addr) continue;
        trans.set_address(addr - r.base);  // 裝置只看到相對位移
        out[static_cast<int>(i)]->b_transport(trans, delay);
        trans.set_address(addr);  // 封包是 initiator 的：還回去的時候要和收到的一樣
        return;
    }
    trans.set_response_status(::tlm::TLM_ADDRESS_ERROR_RESPONSE);
}

}  // namespace bitexact::tlm
