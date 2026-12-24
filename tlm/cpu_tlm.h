// tlm/cpu_tlm.h — 核心的 TLM 外殼（Step 40、41）：裡面還是同一個 Hart。
//
// Hart 只認得 Bus 介面，BusPort 實作它（bus_port.h）。Hart 完全不知道自己在 SystemC 裡。
//
// 核心可以先跑一段再對時（quantum）：每走一步就 wait() 最準也最慢；一次走 Q 步，裝置的事件要等到對時才看得到，
// 所以中斷最多晚 Q 步。讀寫 NPU、CLINT 的暫存器時一定先對時（target_access.h），所以輪詢永遠是準的。
#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/tlm_quantumkeeper.h>

#include <cstdint>
#include <cstdio>
#include <optional>

#include "bitexact/hart.h"
#include "bitexact/system.h"
#include "bus_port.h"
#include "clint_tlm.h"

namespace bitexact::tlm {

// 從中斷線拉起到核心進 trap，隔了幾個週期（不搶匯流排時就是幾步；包含韌體自己關著中斷的時間）。拉起一次算一次：
// 線一直沒放下、連續進好幾次 trap 時，後面那幾次沒有「拉起」可以量。
struct IrqLatency {
    uint64_t count = 0, total = 0, max = 0;
};

class CpuTlm : public sc_core::sc_module {
  public:
    BusPort bus{"bus"};
    sc_core::sc_in<bool> external_irq{"external_irq"}, timer_irq{"timer_irq"}, software_irq{"software_irq"};

    // period：一步（退休一條指令、一次 trap，或停在 wfi）的時間。clint：time CSR 從它的 mtime 來。
    CpuTlm(const sc_core::sc_module_name& name, sc_core::sc_time period, const ClintTlm& clint);

    // 跑到 tohost 有結果或滿 max_steps 步，然後停下整個模擬（sc_stop）。在 sc_start 之前設定。
    void configure(uint32_t entry, const ToHost& tohost, uint64_t max_steps, std::FILE* trace);
    RunResult result() { return log_.finish(*tohost_); }
    Hart& hart() { return hart_; }
    const IrqLatency& irq_latency() const { return latency_; }

  private:
    void run();
    void sample_irqs();
    void sleep();
    void on_external() { external_since_ = sc_core::sc_time_stamp(); }
    void on_timer() { timer_since_ = sc_core::sc_time_stamp(); }
    void record_latency(uint32_t cause);

    Hart hart_{bus};
    sc_core::sc_time period_;
    const ClintTlm& clint_;
    tlm_utils::tlm_quantumkeeper keeper_;
    RunLog log_;
    const ToHost* tohost_ = nullptr;
    uint64_t max_steps_ = 0;
    std::FILE* trace_ = nullptr;
    std::optional<sc_core::sc_time> external_since_, timer_since_;  // 線拉起來的時刻；量過就清掉
    IrqLatency latency_;
};

}  // namespace bitexact::tlm
