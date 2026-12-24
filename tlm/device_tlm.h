// tlm/device_tlm.h — 把任何一個現有的 Device（include/bitexact/device.h）包成 TLM 的 target（Step 40）。
// RAM、console、tohost 都用這一個，裝置的程式不用改。
#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_target_socket.h>

#include "bitexact/device.h"

namespace bitexact::tlm {

class DeviceTlm : public sc_core::sc_module {
  public:
    tlm_utils::simple_target_socket<DeviceTlm> socket{"socket"};

    // latency：每一筆存取花的時間。
    DeviceTlm(const sc_core::sc_module_name& name, Device& dev, sc_core::sc_time latency = sc_core::SC_ZERO_TIME)
        : sc_core::sc_module(name), dev_(dev), latency_(latency) {
        socket.register_b_transport(this, &DeviceTlm::b_transport);
    }

  private:
    void b_transport(::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);

    Device& dev_;
    sc_core::sc_time latency_;
};

}  // namespace bitexact::tlm
