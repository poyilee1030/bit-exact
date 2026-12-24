// tlm/bus_tlm.h — TLM-2.0 的匯流排（Step 40）：收一筆交易，查位址表，轉給對的裝置。
//
// 一筆交易 = 一個 tlm_generic_payload（命令、位址、資料指標、長度、回應狀態）加上「到目前為止花了多久」。
// 匯流排只改兩樣東西：把位址換成裝置內的位移（回來之前換回去）、把自己的延遲加上去。
// 找不到裝置，或頭尾不在同一個裝置裡：回應 TLM_ADDRESS_ERROR_RESPONSE，不往下傳。
#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/multi_passthrough_initiator_socket.h>
#include <tlm_utils/multi_passthrough_target_socket.h>

#include <cstdint>
#include <vector>

namespace bitexact::tlm {

class BusTlm : public sc_core::sc_module {
  public:
    tlm_utils::multi_passthrough_target_socket<BusTlm> in{"in"};      // 每個 initiator 接一條
    tlm_utils::multi_passthrough_initiator_socket<BusTlm> out{"out"};  // 每個裝置一條，順序和 map() 相同

    // latency：匯流排自己花的時間（每一筆都加）。
    explicit BusTlm(const sc_core::sc_module_name& name, sc_core::sc_time latency = sc_core::SC_ZERO_TIME);

    // 把裝置接在 [base, base + size)。重疊、超出 32 位元位址空間：丟 std::invalid_argument。
    void map(uint32_t base, uint32_t size, ::tlm::tlm_target_socket<>& device);

  private:
    struct Region {
        uint64_t base, end;  // 半開區間；end 可以是 2^32，所以用 64 位元
    };
    void b_transport(int id, ::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);

    std::vector<Region> regions_;
    sc_core::sc_time latency_;
};

}  // namespace bitexact::tlm
