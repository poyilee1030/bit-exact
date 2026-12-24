#include "bitexact/csr.h"

namespace bitexact {

namespace {
// misa：MXL = 1（XLEN 32）放在 [31:30]；擴充字母 A..Z 對到 bit 0..25：I 與 M（Step 8）。
constexpr uint32_t kMisaValue = (1u << 30) | (1u << ('I' - 'A')) | (1u << ('M' - 'A'));
// mstatus 寫得進去的位元：MIE、MPIE。MPP 只有 M-mode，固定 11。
constexpr uint32_t kMstatusWritable = mstatus::kMie | mstatus::kMpie;
// mie：沒有 S-mode，只有 M-mode 的軟體、計時器、外部中斷致能（bit 3、7、11）。
constexpr uint32_t kMieWritable = (1u << 3) | (1u << 7) | (1u << 11);

// pmpcfg 的一個位元組：R(0)、W(1)、X(2)、A(4:3) 存得住；bit 6:5 保留、L(7) 固定 0（D15：沒有鎖定的項目，
// 所以只有 M-mode 的這個模型永遠不受 PMP 限制）。R = 0、W = 1 是保留組合，W 丟掉（和 Spike 一樣）。
uint32_t legal_pmpcfg(uint32_t v) {
    uint32_t out = 0;
    for (unsigned k = 0; k < 4; ++k) {
        uint32_t b = (v >> (8 * k)) & 0x1F;
        if ((b & 1) == 0) b &= ~2u;
        out |= b << (8 * k);
    }
    return out;
}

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
        case csr::kMstatush: value = 0; return true;
        case csr::kMcountinhibit: value = mcountinhibit_; return true;
        case csr::kMisa: value = kMisaValue; return true;
        case csr::kMie: value = mie_; return true;
        case csr::kMip: value = mip(); return true;
        case csr::kMtvec: value = mtvec_; return true;
        case csr::kMscratch: value = mscratch_; return true;
        case csr::kMepc: value = mepc_; return true;
        case csr::kMcause: value = mcause_; return true;
        case csr::kMtval: value = mtval_; return true;
        case csr::kMcycle: value = lo(mcycle_); return true;
        case csr::kMinstret: value = lo(minstret_); return true;
        case csr::kMcycleh: value = hi(mcycle_); return true;
        case csr::kMinstreth: value = hi(minstret_); return true;
        // Zicntr：使用者層的唯讀別名。
        case csr::kCycle: value = lo(mcycle_); return true;
        case csr::kTime: value = lo(time_); return true;
        case csr::kInstret: value = lo(minstret_); return true;
        case csr::kCycleh: value = hi(mcycle_); return true;
        case csr::kTimeh: value = hi(time_); return true;
        case csr::kInstreth: value = hi(minstret_); return true;
        // 沒有 trigger：tselect 只能是 0，tdata1 的 type = 0 表示「這裡沒有 trigger」。
        case csr::kTselect:
        case csr::kTdata1:
        case csr::kTdata2: value = 0; return true;
        // 這四個是規格要求一定要有的唯讀 ID；0 表示「沒有提供」。
        case csr::kMvendorid:
        case csr::kMarchid:
        case csr::kMimpid:
        case csr::kMhartid: value = 0; return true;
        default: break;
    }
    if (addr >= csr::kPmpcfg0 && addr < csr::kPmpcfg0 + 4) {
        value = pmpcfg_[addr - csr::kPmpcfg0];
        return true;
    }
    if (addr >= csr::kPmpaddr0 && addr < csr::kPmpaddr0 + 16) {
        value = pmpaddr_[addr - csr::kPmpaddr0];
        return true;
    }
    return false;  // 不存在：讓 Hart 報非法指令，不能默默讀成 0
}

bool CsrFile::write(uint16_t addr, uint32_t value) {
    // 位址的 [11:10] 是 11：唯讀（特權規格的 CSR 位址慣例）。
    if ((addr >> 10) == 3) return false;
    switch (addr) {
        case csr::kMstatus: set_mstatus(value); return true;
        case csr::kMisa: return true;  // 可寫但不可改（WARL 的合法值只有一個）
        case csr::kMie: mie_ = value & kMieWritable; return true;
        case csr::kMip: return true;  // 三個待決位元都是裝置拉的：寫入沒有作用（WARL）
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
        case csr::kMstatush: return true;  // 高半部的欄位全部固定 0（小端序、沒有 H 擴充）
        case csr::kMcountinhibit:
            // 只有 CY、IR 兩個位元；TM 沒有對應的計數器（time 不能停），沒有 hpm 計數器。
            mcountinhibit_ = value & (mcountinhibit::kCy | mcountinhibit::kIr);
            return true;
        case csr::kTselect:
        case csr::kTdata1:
        case csr::kTdata2: return true;  // 沒有 trigger：寫入合法，但什麼都存不住
        default: break;
    }
    if (addr >= csr::kPmpcfg0 && addr < csr::kPmpcfg0 + 4) {
        pmpcfg_[addr - csr::kPmpcfg0] = legal_pmpcfg(value);
        return true;
    }
    if (addr >= csr::kPmpaddr0 && addr < csr::kPmpaddr0 + 16) {
        pmpaddr_[addr - csr::kPmpaddr0] = value;  // 粒度 4 位元組（G = 0）：每個位元都存得住
        return true;
    }
    return false;
}

bool CsrFile::is_constant(uint16_t addr) const {
    return addr == csr::kTdata1 || addr == csr::kTdata2;
}

void CsrFile::set_mstatus(uint32_t v) {
    mstatus_ = (v & kMstatusWritable) | mstatus::kMpp;
}

void CsrFile::retire() {
    if (!wrote_mcycle_ && !(inhibit_now_ & mcountinhibit::kCy)) ++mcycle_;
    if (!wrote_minstret_ && !(inhibit_now_ & mcountinhibit::kIr)) ++minstret_;
    wrote_mcycle_ = wrote_minstret_ = false;
}

void CsrFile::discard() {
    wrote_mcycle_ = wrote_minstret_ = false;
}

}  // namespace bitexact
