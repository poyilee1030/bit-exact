// tlm/arbiter_tlm.h — 匯流排的仲裁（Step 42，docs/bus-spec.md）：一次只服務一筆，其他的等。
//
// 夾在 master（核心、NPU 的 DMA）和 BusTlm（查位址表）中間。一筆交易有四個階段：
//   BEGIN_REQ  master → 仲裁：我要用匯流排（從這一刻開始等）
//   END_REQ    仲裁 → master：輪到你了
//   BEGIN_RESP 仲裁 → master：做完了
//   END_RESP   master → 仲裁：收到（之後仲裁才放開這個封包）
//
// 時刻：要求在週期的開頭送出；仲裁在這個週期過了 1/4 才決定，所以同一個週期送來的要求都看得到，
// 不用管 SystemC 先叫誰；回應在最後一個週期過了 3/4 送出。b_transport 直接通過，不花時間。
#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/multi_passthrough_target_socket.h>
#include <tlm_utils/simple_initiator_socket.h>

#include <cstdint>
#include <vector>

namespace bitexact::tlm {

enum class BusPolicy { Fixed, RoundRobin };  // 固定：先接上的 master 優先

struct MasterStats {
    uint64_t count = 0;     // 幾筆
    uint64_t busy = 0;      // 佔用匯流排幾個週期
    uint64_t wait = 0;      // 等了幾個週期
    uint64_t max_wait = 0;  // 等最久的一筆
};

class ArbiterTlm : public sc_core::sc_module {
  public:
    tlm_utils::multi_passthrough_target_socket<ArbiterTlm> in{"in"};  // 每個 master 一條，編號照接上的順序
    tlm_utils::simple_initiator_socket<ArbiterTlm> out{"out"};

    // width：一個週期搬幾個位元組。
    ArbiterTlm(const sc_core::sc_module_name& name, sc_core::sc_time period, BusPolicy policy, uint32_t width);

    const MasterStats& stats(size_t master) const { return slots_.at(master).stats; }

  private:
    struct Slot {
        ::tlm::tlm_generic_payload* waiting = nullptr;  // 等著被服務的那一筆（一個 master 一次最多一筆）
        uint64_t since = 0;                             // 第幾個週期送出的
        MasterStats stats;
    };
    void end_of_elaboration() override { slots_.resize(in.size()); }
    void b_transport(int, ::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay) { out->b_transport(trans, delay); }
    ::tlm::tlm_sync_enum nb_transport_fw(int id, ::tlm::tlm_generic_payload& trans, ::tlm::tlm_phase& phase, sc_core::sc_time& t);
    void run();
    int pick();
    void serve(int id);
    uint64_t cycle() const { return sc_core::sc_time_stamp().value() / period_.value(); }

    sc_core::sc_time period_;
    BusPolicy policy_;
    uint32_t width_;
    std::vector<Slot> slots_;
    int last_ = -1;  // 上一個被服務的（輪流用）
    sc_core::sc_event requested_;
};

}  // namespace bitexact::tlm
