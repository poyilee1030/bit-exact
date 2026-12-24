#include "bus_port.h"

#include <utility>

namespace bitexact::tlm {

BusPort::BusPort(const char* name) : socket(name) { socket.register_nb_transport_bw(this, &BusPort::nb_transport_bw); }

namespace {
void fill(::tlm::tlm_generic_payload& trans, ::tlm::tlm_command cmd, uint32_t addr, unsigned char* data, unsigned size) {
    trans.set_command(cmd);
    trans.set_address(addr);
    trans.set_data_ptr(data);
    trans.set_data_length(size);
    trans.set_streaming_width(size);
    trans.set_byte_enable_ptr(nullptr);
    trans.set_dmi_allowed(false);
    // 每一筆都要重設：沒有人接手的話，回來的就是「還沒有人處理」，不會是上一筆留下的 OK。
    trans.set_response_status(::tlm::TLM_INCOMPLETE_RESPONSE);
}
}  // namespace

MemResult BusPort::transport(::tlm::tlm_command cmd, uint32_t addr, unsigned char* data, unsigned size, bool arbitrate) {
    require(!in_use_, "BusPort：上一筆的封包還有人拿著");
    fill(trans_, cmd, addr, data, size);
    if (arbitrate) queue(trans_);
    else socket->b_transport(trans_, local_time);
    return trans_.is_response_ok() ? MemResult::Ok : MemResult::AccessFault;
}

void BusPort::queue(::tlm::tlm_generic_payload& trans) {
    const bool burst = &trans == &burst_;
    (burst ? burst_in_use_ : in_use_) = true;
    trans.acquire();
    ::tlm::tlm_phase phase = ::tlm::BEGIN_REQ;
    sc_core::sc_time t = sc_core::SC_ZERO_TIME;
    const ::tlm::tlm_sync_enum r = socket->nb_transport_fw(trans, phase, t);
    require(r == ::tlm::TLM_ACCEPTED, "BusPort：BEGIN_REQ 沒有被接受");
    sc_core::wait(burst ? burst_response_ : response_);
    trans.release();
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

void BusPort::occupy(uint32_t bytes) {
    require(!burst_in_use_, "BusPort：上一筆突發還沒做完");
    fill(burst_, ::tlm::TLM_IGNORE_COMMAND, 0, nullptr, bytes);
    queue(burst_);
}

// END_REQ：輪到這一筆了。BEGIN_RESP：做完了；叫醒等著的人，並且在同一次呼叫裡就回答 END_RESP。
::tlm::tlm_sync_enum BusPort::nb_transport_bw(::tlm::tlm_generic_payload& trans, ::tlm::tlm_phase& phase, sc_core::sc_time&) {
    if (phase != ::tlm::BEGIN_RESP) return ::tlm::TLM_ACCEPTED;
    (&trans == &burst_ ? burst_response_ : response_).notify();
    phase = ::tlm::END_RESP;
    return ::tlm::TLM_UPDATED;
}

}  // namespace bitexact::tlm
