// tlm/clint_tlm.h — CLINT 的 TLM 外殼（Step 41）：裡面還是同一個 Clint。
//
// 原本每一步加一次 mtime、比一次大小。這裡不數：mtime 由模擬的時間算出來，下一次計時器中斷在什麼時候也算得出來，
// 排一個事件在那一刻叫醒自己就好。
//
// 時刻的約定（NpuTlm 也一樣）：核心第 k 步在 k 個週期的開頭；裝置的「這個週期走完」在下一步的半個週期之前。
// 兩邊永遠不在同一個時刻動作，就不用擔心 SystemC 先叫誰。
#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_target_socket.h>

#include "bitexact/clint.h"

namespace bitexact::tlm {

class ClintTlm : public sc_core::sc_module {
  public:
    tlm_utils::simple_target_socket<ClintTlm> socket{"socket"};
    sc_core::sc_out<bool> timer_irq{"timer_irq"};
    sc_core::sc_out<bool> software_irq{"software_irq"};

    // period：mtime 多久加 1。
    ClintTlm(const sc_core::sc_module_name& name, sc_core::sc_time period);

    // mtime = 時間 / period + 這個數（程式改過 mtime 才不是 0）。核心用它算 time CSR。
    uint64_t mtime_offset() const { return offset_; }

  private:
    void b_transport(::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);
    void update();

    Clint clint_;
    sc_core::sc_time period_;
    uint64_t offset_ = 0;
    sc_core::sc_event changed_;  // 暫存器被改過，或排好的時間到了
};

}  // namespace bitexact::tlm
