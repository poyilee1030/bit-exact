// tlm/cpu_tlm.h — 核心的 TLM 外殼（Step 40）：裡面還是同一個 Hart。
//
// Hart 只認得 Bus 介面（read、write）。BusPort 實作這個介面：每一次呼叫變成一筆 b_transport，
// 回應狀態不是 OK 就回報 AccessFault，Hart 再把它變成例外。Hart 完全不知道自己在 SystemC 裡。
#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>

#include <cstdint>
#include <cstdio>

#include "bitexact/bus.h"
#include "bitexact/hart.h"
#include "bitexact/system.h"

namespace bitexact::tlm {

class BusPort : public Bus {
  public:
    tlm_utils::simple_initiator_socket<BusPort> socket;

    explicit BusPort(const char* name) : socket(name) {}
    MemResult read(uint32_t addr, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t addr, unsigned size, uint32_t value) override;
    // 上次取走之後，每一筆交易花的時間加起來。
    sc_core::sc_time take_delay() {
        const sc_core::sc_time d = delay_;
        delay_ = sc_core::SC_ZERO_TIME;
        return d;
    }

  private:
    MemResult transport(::tlm::tlm_command cmd, uint32_t addr, unsigned char* data, unsigned size);
    ::tlm::tlm_generic_payload trans_;  // 重複用同一個：b_transport 回來之後就沒有人留著它
    sc_core::sc_time delay_;
};

class CpuTlm : public sc_core::sc_module {
  public:
    BusPort bus{"bus"};

    // period：一步（退休一條指令、一次 trap，或停在 wfi）的時間。
    CpuTlm(const sc_core::sc_module_name& name, sc_core::sc_time period);

    // 跑到 tohost 有結果或滿 max_steps 步，然後停下整個模擬（sc_stop）。在 sc_start 之前設定。
    void configure(uint32_t entry, const ToHost& tohost, uint64_t max_steps, std::FILE* trace);
    RunResult result() { return log_.finish(*tohost_); }
    Hart& hart() { return hart_; }

  private:
    void run();

    Hart hart_{bus};
    sc_core::sc_time period_;
    RunLog log_;
    const ToHost* tohost_ = nullptr;
    uint64_t max_steps_ = 0;
    std::FILE* trace_ = nullptr;
};

}  // namespace bitexact::tlm
