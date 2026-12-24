// tlm/bus_port.h — 把 Bus 介面（read、write）接上 TLM（Step 40）。核心與 NPU 的 DMA 各有一個。
//
// 兩種走法：
//   b_transport：一次呼叫就走完整筆交易。取指令、NPU 模型讀寫內容都用它。
//   nb_transport（arbitrated，Step 42）：送出要求，等仲裁輪到自己、做完，才回來。中間別人可以插進來。
// 回應狀態不是 OK 就回報 AccessFault。
#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>

#include <cstdint>
#include <stdexcept>

#include "bitexact/bus.h"

namespace bitexact::tlm {

// 四個階段的約定被違反：接線或模型寫錯，不是模擬中會發生的事。sc_assert 在 Release 會消失，所以自己丟。
inline void require(bool ok, const char* what) {
    if (!ok) throw std::logic_error(what);
}

class BusPort : public Bus, private ::tlm::tlm_mm_interface {
  public:
    tlm_utils::simple_initiator_socket<BusPort> socket;

    explicit BusPort(const char* name);
    MemResult read(uint32_t addr, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t addr, unsigned size, uint32_t value) override;
    // 取指令不佔匯流排：假設核心有自己的指令記憶體（docs/bus-spec.md 第 1 節）。
    MemResult fetch(uint32_t addr, uint32_t& insn) override;

    // 佔用匯流排、不搬內容的一筆突發（TLM_IGNORE_COMMAND）：NPU 的 DMA 用。等到做完才回來，要在 SC_THREAD 裡呼叫。
    // 送出之後不能收回（真的匯流排協定也一樣）。
    void occupy(uint32_t bytes);

    // read、write 要不要經過仲裁。
    bool arbitrated = false;
    // 發起的人跑在模擬的時間前面多少。每一筆交易帶著它往下傳，回來時加上了花掉的時間（或因為對時而歸零）。
    sc_core::sc_time local_time;

  private:
    MemResult transport(::tlm::tlm_command cmd, uint32_t addr, unsigned char* data, unsigned size, bool arbitrate);
    ::tlm::tlm_sync_enum nb_transport_bw(::tlm::tlm_generic_payload& trans, ::tlm::tlm_phase& phase, sc_core::sc_time& t);
    void queue(::tlm::tlm_generic_payload& trans);  // nb_transport：送出要求，等到做完
    void free(::tlm::tlm_generic_payload* trans) override { (trans == &burst_ ? burst_in_use_ : in_use_) = false; }

    // 重複用同一個封包：b_transport 回來之後就沒有人留著它；nb_transport 則要等大家都放手（引用數歸零，free 被叫）。
    // 突發自己有一個：NPU 被重設又馬上啟動時，上一筆突發可能還在排隊，這時 NPU 模型又要讀層紀錄。
    ::tlm::tlm_generic_payload trans_{this}, burst_{this};
    bool in_use_ = false, burst_in_use_ = false;
    sc_core::sc_event response_, burst_response_;
};

}  // namespace bitexact::tlm
