#include "bus_port.h"

#include <utility>

namespace bitexact::tlm {

BusPort::BusPort(const char* name) : socket(name) { socket.register_nb_transport_bw(this, &BusPort::nb_transport_bw); }

MemResult BusPort::transport(::tlm::tlm_command cmd, uint32_t addr, unsigned char* data, unsigned size, bool arbitrate) {
    trans_.set_command(cmd);
    trans_.set_address(addr);
    trans_.set_data_ptr(data);
    trans_.set_data_length(size);
    trans_.set_streaming_width(size);
    trans_.set_byte_enable_ptr(nullptr);
    trans_.set_dmi_allowed(false);
    // 每一筆都要重設：沒有人接手的話，回來的就是「還沒有人處理」，不會是上一筆留下的 OK。
    trans_.set_response_status(::tlm::TLM_INCOMPLETE_RESPONSE);
    if (!arbitrate) {
        socket->b_transport(trans_, local_time);
    } else {
        require(!in_use_, "BusPort：上一筆的封包還有人拿著");
        in_use_ = true;
        trans_.acquire();
        ::tlm::tlm_phase phase = ::tlm::BEGIN_REQ;
        sc_core::sc_time t = sc_core::SC_ZERO_TIME;
        const ::tlm::tlm_sync_enum r = socket->nb_transport_fw(trans_, phase, t);
        require(r == ::tlm::TLM_ACCEPTED, "BusPort：BEGIN_REQ 沒有被接受");
        sc_core::wait(response_);
        trans_.release();
    }
    return trans_.is_response_ok() ? MemResult::Ok : MemResult::AccessFault;
}

MemResult BusPort::read(uint32_t addr, unsigned size, uint32_t& value) {
    unsigned char data[4] = {};
    const MemResult r = transport(::tlm::TLM_READ_COMMAND, addr, data, size, arbitrated);
    if (r != MemResult::Ok) return r;
    value = 0;
    for (unsigned k = 0; k < size; ++k) value |= uint32_t{data[k]} << (8 * k);
    return r;
}

MemResult BusPort::write(uint32_t addr, unsigned size, uint32_t value) {
    unsigned char data[4];
    for (unsigned k = 0; k < 4; ++k) data[k] = static_cast<unsigned char>(value >> (8 * k));
    return transport(::tlm::TLM_WRITE_COMMAND, addr, data, size, arbitrated);
}

MemResult BusPort::fetch(uint32_t addr, uint32_t& insn) {
    const bool keep = std::exchange(arbitrated, false);
    const MemResult r = read(addr, 4, insn);
    arbitrated = keep;
    return r;
}

void BusPort::occupy(uint32_t bytes) { transport(::tlm::TLM_IGNORE_COMMAND, 0, nullptr, bytes, true); }

// END_REQ：輪到這一筆了。BEGIN_RESP：做完了；叫醒等著的人，並且在同一次呼叫裡就回答 END_RESP。
::tlm::tlm_sync_enum BusPort::nb_transport_bw(::tlm::tlm_generic_payload&, ::tlm::tlm_phase& phase, sc_core::sc_time&) {
    if (phase != ::tlm::BEGIN_RESP) return ::tlm::TLM_ACCEPTED;
    response_.notify();
    phase = ::tlm::END_RESP;
    return ::tlm::TLM_UPDATED;
}

}  // namespace bitexact::tlm
