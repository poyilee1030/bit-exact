#include "device_tlm.h"

namespace bitexact::tlm {

void DeviceTlm::b_transport(::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay) {
    delay += latency_;
    const unsigned len = trans.get_data_length();
    // 用不到的功能要明白地拒絕，不能裝作沒看到：呼叫的人會以為做了。
    if (trans.get_byte_enable_ptr() != nullptr) {
        trans.set_response_status(::tlm::TLM_BYTE_ENABLE_ERROR_RESPONSE);
        return;
    }
    if ((len != 1 && len != 2 && len != 4) || trans.get_streaming_width() < len) {
        trans.set_response_status(::tlm::TLM_BURST_ERROR_RESPONSE);
        return;
    }
    unsigned char* data = trans.get_data_ptr();  // 小端序：data[0] 是最低位
    const auto offset = static_cast<uint32_t>(trans.get_address());
    MemResult r = MemResult::Ok;
    if (trans.is_read()) {
        uint32_t value = 0;
        r = dev_.read(offset, len, value);
        if (r == MemResult::Ok)
            for (unsigned k = 0; k < len; ++k) data[k] = static_cast<unsigned char>(value >> (8 * k));
    } else if (trans.is_write()) {
        uint32_t value = 0;
        for (unsigned k = 0; k < len; ++k) value |= uint32_t{data[k]} << (8 * k);
        r = dev_.write(offset, len, value);
    }
    // 裝置拒絕（例如唯讀的暫存器、不對的大小）：不是位址錯，是這個裝置不接受。
    trans.set_response_status(r == MemResult::Ok ? ::tlm::TLM_OK_RESPONSE : ::tlm::TLM_GENERIC_ERROR_RESPONSE);
}

}  // namespace bitexact::tlm
