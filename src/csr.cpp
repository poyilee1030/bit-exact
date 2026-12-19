#include "bitexact/csr.h"

namespace bitexact {

namespace {
// misa：MXL = 1（XLEN 32）放在 [31:30]；擴充字母 A..Z 對到 bit 0..25。這一步只有 I（M 在 Step 8）。
constexpr uint32_t kMisaValue = (1u << 30) | (1u << ('I' - 'A'));
// mstatus 寫得進去的位元：MIE、MPIE。MPP 只有 M-mode，固定 11。
constexpr uint32_t kMstatusWritable = mstatus::kMie | mstatus::kMpie;
// mie：沒有 S-mode，只有 M-mode 的軟體、計時器、外部中斷致能（bit 3、7、11）。
constexpr uint32_t kMieWritable = (1u << 3) | (1u << 7) | (1u << 11);

uint32_t lo(uint64_t v) {
    return static_cast<uint32_t>(v);
}
uint32_t hi(uint64_t v) {
    return static_cast<uint32_t>(v >> 32);
}
uint64_t with_lo(uint64_t v, uint32_t x) {
    return (v & 0xFFFFFFFF00000000u) | x;
}
uint64_t with_hi(uint64_t v, uint32_t x) {
    return (v & 0x00000000FFFFFFFFu) | (uint64_t{x} << 32);
}
}  // namespace

bool CsrFile::read(uint16_t addr, uint32_t& value) const {
    switch (addr) {
        case csr::kMstatus: value = mstatus_; return true;
        case csr::kMisa: value = kMisaValue; return true;
        case csr::kMie: value = mie_; return true;
        case csr::kMtvec: value = mtvec_; return true;
        case csr::kMscratch: value = mscratch_; return true;
        case csr::kMepc: value = mepc_; return true;
        case csr::kMcause: value = mcause_; return true;
        case csr::kMtval: value = mtval_; return true;
        case csr::kMcycle: value = lo(mcycle_); return true;
        case csr::kMinstret: value = lo(minstret_); return true;
        case csr::kMcycleh: value = hi(mcycle_); return true;
        case csr::kMinstreth: value = hi(minstret_); return true;
        // 這四個是規格要求一定要有的唯讀 ID；0 表示「沒有提供」。
        case csr::kMvendorid:
        case csr::kMarchid:
        case csr::kMimpid:
        case csr::kMhartid: value = 0; return true;
        default: return false;  // 不存在：讓 Hart 報非法指令，不能默默讀成 0
    }
}

bool CsrFile::write(uint16_t addr, uint32_t value) {
    // 位址的 [11:10] 是 11：唯讀（特權規格的 CSR 位址慣例）。
    if ((addr >> 10) == 3) return false;
    switch (addr) {
        case csr::kMstatus: set_mstatus(value); return true;
        case csr::kMisa: return true;  // 可寫但不可改（WARL 的合法值只有一個）
        case csr::kMie: mie_ = value & kMieWritable; return true;
        case csr::kMtvec: mtvec_ = value & ~3u; return true;  // 只支援 direct 模式（D12）
        case csr::kMscratch: mscratch_ = value; return true;
        case csr::kMepc: set_mepc(value); return true;
        case csr::kMcause: mcause_ = value; return true;
        case csr::kMtval: mtval_ = value; return true;
        case csr::kMcycle:
            mcycle_ = with_lo(mcycle_, value);
            wrote_mcycle_ = true;
            return true;
        case csr::kMcycleh:
            mcycle_ = with_hi(mcycle_, value);
            wrote_mcycle_ = true;
            return true;
        case csr::kMinstret:
            minstret_ = with_lo(minstret_, value);
            wrote_minstret_ = true;
            return true;
        case csr::kMinstreth:
            minstret_ = with_hi(minstret_, value);
            wrote_minstret_ = true;
            return true;
        default: return false;
    }
}

void CsrFile::set_mstatus(uint32_t v) {
    mstatus_ = (v & kMstatusWritable) | mstatus::kMpp;
}

void CsrFile::retire() {
    if (!wrote_mcycle_) ++mcycle_;
    if (!wrote_minstret_) ++minstret_;
    wrote_mcycle_ = wrote_minstret_ = false;
}

void CsrFile::discard() {
    wrote_mcycle_ = wrote_minstret_ = false;
}

}  // namespace bitexact
