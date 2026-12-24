#include "device_tlm.h"

#include "target_access.h"

namespace bitexact::tlm {

void DeviceTlm::b_transport(::tlm::tlm_generic_payload& trans, sc_core::sc_time& delay) {
    delay += latency_;
    access_device(dev_, trans);
}

}  // namespace bitexact::tlm
