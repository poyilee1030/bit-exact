#include "cpu_tlm.h"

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
    socket->b_transport(trans_, delay_);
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

CpuTlm::CpuTlm(const sc_core::sc_module_name& name, sc_core::sc_time period) : sc_core::sc_module(name), period_(period) {
    SC_HAS_PROCESS(CpuTlm);
    SC_THREAD(run);
    set_stack_size(1u << 20);  // 預設的堆疊放不下 sanitizer 建置的 printf
}

void CpuTlm::configure(uint32_t entry, const ToHost& tohost, uint64_t max_steps, std::FILE* trace) {
    hart_.set_pc(entry);
    tohost_ = &tohost;
    max_steps_ = max_steps;
    trace_ = trace;
}

void CpuTlm::run() {
    while (!tohost_->done() && log_.steps() < max_steps_) {
        const uint32_t pc = hart_.pc();
        const StepResult s = hart_.step();
        log_.record(pc, s, hart_.last_commit(), trace_);
        wait(period_ + bus.take_delay());  // 讓別人也走到這個時間
        hart_.csrs().set_time(log_.steps());
    }
    sc_core::sc_stop();
}

}  // namespace bitexact::tlm
