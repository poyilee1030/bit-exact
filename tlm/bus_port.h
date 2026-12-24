// tlm/bus_port.h — 把 Bus 介面（read、write）接上 TLM（Step 40）：每一次呼叫變成一筆 b_transport，
// 回應狀態不是 OK 就回報 AccessFault。核心與 NPU 的 DMA 各有一個。
#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>

#include <cstdint>

#include "bitexact/bus.h"

namespace bitexact::tlm {

class BusPort : public Bus {
  public:
    tlm_utils::simple_initiator_socket<BusPort> socket;

    explicit BusPort(const char* name) : socket(name) {}
    MemResult read(uint32_t addr, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t addr, unsigned size, uint32_t value) override;
    // 發起的人跑在模擬的時間前面多少。每一筆交易帶著它往下傳，回來時加上了花掉的時間（或因為對時而歸零）。
    sc_core::sc_time local_time;

  private:
    MemResult transport(::tlm::tlm_command cmd, uint32_t addr, unsigned char* data, unsigned size);
    ::tlm::tlm_generic_payload trans_;  // 重複用同一個：b_transport 回來之後就沒有人留著它
};

}  // namespace bitexact::tlm
