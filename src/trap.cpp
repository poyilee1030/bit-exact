#include "bitexact/trap.h"

namespace bitexact {

uint32_t enter_trap(CsrFile& csrs, uint32_t pc, uint32_t cause, uint32_t tval) {
    csrs.set_mepc(pc);  // 出事的那條指令；ecall 之後要跳過它，是處理程式自己加 4
    csrs.set_mcause(cause);
    csrs.set_mtval(tval);
    // 進 trap 時關中斷，並把原本的 MIE 存到 MPIE；MPP 記下原本的特權等級（只有 M）。
    const uint32_t s = csrs.mstatus();
    const uint32_t mpie = (s & mstatus::kMie) ? mstatus::kMpie : 0;
    csrs.set_mstatus((s & ~(mstatus::kMie | mstatus::kMpie)) | mpie);
    return csrs.mtvec();  // direct 模式：所有例外都跳到同一個位址
}

uint32_t leave_trap(CsrFile& csrs) {
    // MRET：MIE ← MPIE、MPIE ← 1、MPP ← 最低特權（只有 M，所以還是 M）。
    const uint32_t s = csrs.mstatus();
    const uint32_t mie = (s & mstatus::kMpie) ? mstatus::kMie : 0;
    csrs.set_mstatus((s & ~mstatus::kMie) | mie | mstatus::kMpie);
    return csrs.mepc();
}

}  // namespace bitexact
