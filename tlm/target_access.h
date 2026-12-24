// tlm/target_access.h — 把一筆交易做在一個 Device 上（Step 40 的 DeviceTlm 搬出來，Step 41 的 NpuTlm、ClintTlm 共用）。
#pragma once

#include <tlm>

#include "bitexact/device.h"

namespace bitexact::tlm {

// 檢查封包、讀或寫、填回應狀態。位址已經是裝置內的位移。
void access_device(Device& dev, ::tlm::tlm_generic_payload& trans);

// 暫存器的存取要準：呼叫的人（核心）可能跑在前面，先等到它說的那個時間，才看得到、改得到正確的狀態。
// 會呼叫 wait()，所以發起的人要是 SC_THREAD。
void sync_to_caller(sc_core::sc_time& delay);

}  // namespace bitexact::tlm
