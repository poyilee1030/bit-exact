// tlm/npu_tlm.h — NPU 的 TLM 外殼（Step 41）：裡面還是同一個 NpuDevice。
//
// 它同時是兩種角色：暫存器被核心讀寫時是 target；DMA 讀寫 RAM 時是 initiator，走同一條匯流排。
// 啟動時就知道要算幾個週期，所以排一個事件在做完的那一刻，中間不用每個週期叫它（RTL 例外：它真的要一個時脈一個時脈走）。
// 時刻的約定見 clint_tlm.h。
//
// 匯流排會讓 DMA 等的時候（burst_bytes 不是 0，Step 42），做完的時刻事先算不出來：改成照著這一層的每一次搬運
// （npu::BusPhase）一筆一筆去要匯流排，最後一筆回來才算做完，CYCLES 是實際花的週期。
#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_target_socket.h>

#include "bitexact/npu/device.h"
#include "bus_port.h"

namespace bitexact::tlm {

class NpuTlm : public sc_core::sc_module {
  public:
    tlm_utils::simple_target_socket<NpuTlm> socket{"socket"};
    BusPort dma{"dma"};
    sc_core::sc_out<bool> irq{"irq"};

    // period：NPU 的一個週期。mode、engine：同 NpuDevice。
    // burst_bytes：DMA 一筆最多幾個位元組，每一筆都要經過仲裁；0 = 不模擬，時間照規格的公式。
    NpuTlm(const sc_core::sc_module_name& name, sc_core::sc_time period, uint32_t ram_base, uint32_t ram_size,
           npu::NpuDevice::Mode mode, npu::LayerEngine* engine, uint32_t burst_bytes = 0);

  private:
    void b_transport(::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);
    void on_event();
    void play();
    bool wait_until(uint64_t cycle, uint64_t job);
    uint64_t play_phases(uint64_t job);
    void drive_irq() { irq.write(npu_.irq()); }

    sc_core::sc_time period_;
    npu::NpuDevice npu_;
    sc_core::sc_event step_;     // NPU 有事的那一刻
    sc_core::sc_event changed_;  // 中斷線可能變了

    uint32_t burst_bytes_;
    uint64_t job_ = 0, start_ = 0;  // 第幾次啟動（中途重設也加 1）；在第幾個週期啟動的
    sc_core::sc_event job_changed_;
};

}  // namespace bitexact::tlm
