// tlm/npu_tlm.h — NPU 的 TLM 外殼（Step 41）：裡面還是同一個 NpuDevice。
//
// 它同時是兩種角色：暫存器被核心讀寫時是 target；DMA 讀寫 RAM 時是 initiator，走同一條匯流排。
// 啟動時就知道要算幾個週期，所以排一個事件在做完的那一刻，中間不用每個週期叫它（RTL 例外：它真的要一個時脈一個時脈走）。
// 時刻的約定見 clint_tlm.h。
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
    NpuTlm(const sc_core::sc_module_name& name, sc_core::sc_time period, uint32_t ram_base, uint32_t ram_size,
           npu::NpuDevice::Mode mode, npu::LayerEngine* engine);

  private:
    void b_transport(::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);
    void on_event();
    void drive_irq() { irq.write(npu_.irq()); }

    sc_core::sc_time period_;
    npu::NpuDevice npu_;
    sc_core::sc_event step_;     // NPU 有事的那一刻
    sc_core::sc_event changed_;  // 中斷線可能變了
};

}  // namespace bitexact::tlm
