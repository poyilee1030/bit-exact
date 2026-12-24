#include "bus_port.h"

namespace bitexact::tlm {

MemResult BusPort::transport(::tlm::tlm_command cmd, uint32_t addr, unsigned char* data, unsigned size) {
    trans_.set_command(cmd);
    trans_.set_address(addr);
    trans_.set_data_ptr(data);
    trans_.set_data_length(size);
    trans_.set_streaming_width(size);
    trans_.set_byte_enable_ptr(nullptr);
    trans_.set_dmi_allowed(false);
    // 每一筆都要重設：沒有人接手的話，回來的就是「還沒有人處理」，不會是上一筆留下的 OK。
    trans_.set_response_status(::tlm::TLM_INCOMPLETE_RESPONSE);
    socket->b_transport(trans_, local_time);
    return trans_.is_response_ok() ? MemResult::Ok : MemResult::AccessFault;
}

MemResult BusPort::read(uint32_t addr, unsigned size, uint32_t& value) {
    unsigned char data[4] = {};
    const MemResult r = transport(::tlm::TLM_READ_COMMAND, addr, data, size);
    if (r != MemResult::Ok) return r;
    value = 0;
    for (unsigned k = 0; k < size; ++k) value |= uint32_t{data[k]} << (8 * k);
    return r;
}

MemResult BusPort::write(uint32_t addr, unsigned size, uint32_t value) {
    unsigned char data[4];
    for (unsigned k = 0; k < 4; ++k) data[k] = static_cast<unsigned char>(value >> (8 * k));
    return transport(::tlm::TLM_WRITE_COMMAND, addr, data, size);
}

}  // namespace bitexact::tlm
