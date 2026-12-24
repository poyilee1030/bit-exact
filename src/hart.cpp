#include "bitexact/hart.h"

#include <stdexcept>

namespace bitexact {

namespace {

// 把 8／16 位元的值做符號延伸。先轉成同寬的有號型別，再放大到 int32_t，最後轉回 uint32_t：
// 每一步都是 C++20 定義好的轉換，不碰未定義行為。
uint32_t sext8(uint32_t v) {
    return static_cast<uint32_t>(int32_t{static_cast<int8_t>(v)});
}
uint32_t sext16(uint32_t v) {
    return static_cast<uint32_t>(int32_t{static_cast<int16_t>(v)});
}

int32_t as_signed(uint32_t v) {
    return static_cast<int32_t>(v);
}

// M 擴充用：有號延伸成 64 位元、取 64 位元結果的高 32 位元（算術右移在 C++20 定義好了）。
int64_t sext64(uint32_t v) {
    return int64_t{as_signed(v)};
}
uint32_t hi32(int64_t v) {
    return static_cast<uint32_t>(v >> 32);
}
constexpr uint32_t kInt32Min = 0x80000000u;  // -2^31

// 載入／儲存一次搬幾個位元組：B（byte）1、H（halfword）2、W（word）4。
unsigned access_size(Op op) {
    switch (op) {
        case Op::LW:
        case Op::SW: return 4;
        case Op::LH:
        case Op::LHU:
        case Op::SH: return 2;
        default: return 1;
    }
}

}  // namespace

Hart::Hart(Bus& bus, uint32_t reset_pc) : bus_(bus), pc_(reset_pc) {}

void Hart::set_reg(unsigned i, uint32_t value) {
    // 先檢查再轉成 uint8_t：不然 261 會被截成 5，寫到 x5。
    if (i >= x_.size()) throw std::out_of_range("Hart::set_reg: 暫存器編號超過 31");
    write_rd(static_cast<uint8_t>(i), value);
}

void Hart::write_rd(uint8_t rd, uint32_t value) {
    if (rd == 0) return;  // x0 永遠是 0：寫進來的值在這裡丟掉（紀錄裡也不印，和 Spike 一樣）
    x_[rd] = value;
    commit_.rd = rd;
    commit_.rd_value = value;
}

void Hart::record_csr(uint16_t addr) {
    CsrWrite& w = commit_.csr.at(commit_.csr_count++);
    w.addr = addr;
    csrs_.read(addr, w.value);  // 寫完之後讀回來的值：紀錄的是 CSR 現在的狀態
}

void Hart::set_decode_cache(bool on) {
    dcache_on_ = on;
    for (DecodeCacheEntry& e : dcache_) e.valid = false;
    dcache_hits_ = 0;  // 之後的計數只屬於之後的執行
    dcache_misses_ = 0;
}

// 解碼結果只由指令字決定，所以快取的鍵是「指令字」本身，不是 PC：
// 用 PC 找格子（迴圈裡的指令會落在不同格子），但只有格子裡存的指令字和這次取到的相同才算命中。
// 程式改寫了自己（或之後 DMA 寫進新程式），取到的字變了就不會命中：不需要另外作廢，
// 也不依賴程式有沒有執行 fence.i。代價是每一步照樣取指令；省下的是解碼。
const Decoded& Hart::cached_decode(uint32_t insn) {
    DecodeCacheEntry& e = dcache_[(pc_ >> 2) & (kDecodeCacheEntries - 1)];
    if (e.valid && e.key == insn) {
        ++dcache_hits_;
        return e.d;
    }
    ++dcache_misses_;
    e = {insn, true, decode(insn)};
    return e.d;
}

StepResult Hart::step() {
    csrs_.begin_instruction();
    commit_ = Commit{};
    commit_.pc = pc_;

    // 0. 中斷（特權規格）：mstatus.MIE 是 1，而且有一個「致能而且待決」的，就在這條指令之前進 trap，
    // mepc 是還沒執行的這一條。好幾個一起來時：外部 > 軟體 > 計時器。
    // 停在 wfi 的那一條例外：先讓 wfi 做完（退休），下一步才進 trap，所以 mepc 是 wfi 的下一條（規格這樣寫）。
    const uint32_t pending = csrs_.mie() & csrs_.mip();
    const bool was_waiting = waiting_;
    waiting_ = false;
    if (pending && (csrs_.mstatus() & mstatus::kMie) && !was_waiting)
        return raise(pending & mip::kMeip   ? cause::kMachineExternalInterrupt
                     : pending & mip::kMsip ? cause::kMachineSoftwareInterrupt
                                            : cause::kMachineTimerInterrupt,
                     0);

    // 1. 取指令。沒有 C 擴充，指令一定 4 位元組對齊。
    if (pc_ % 4 != 0) return raise(cause::kInstrAddrMisaligned, pc_);
    uint32_t insn = 0;
    if (bus_.read(pc_, 4, insn) != MemResult::Ok) return raise(cause::kInstrAccessFault, pc_);

    // 2. 解碼，讀出來源暫存器。之後的運算都用 uint32_t：加減在無號數上定義好了（繞回），
    // 移位只要移位量在 0..31 也定義好了。
    commit_.insn = insn;
    const Decoded d = dcache_on_ ? cached_decode(insn) : decode(insn);
    const uint32_t a = x_[d.rs1];
    const uint32_t b = x_[d.rs2];
    const uint32_t imm = static_cast<uint32_t>(d.imm);
    uint32_t next = pc_ + 4;

    // 跳躍／分支：目標未對齊就報例外，而且 rd 和 PC 都不能動。
    auto jump_to = [&](uint32_t target) -> bool {
        if (target % 4 != 0) return false;
        next = target;
        return true;
    };

    // 3. 執行。每一種 Op 都列出來、沒有 default：之後新增 Op 而忘了這裡，編譯器會警告（-Wswitch）。
    switch (d.op) {
        case Op::LUI: write_rd(d.rd, imm); break;
        case Op::AUIPC: write_rd(d.rd, pc_ + imm); break;

        case Op::JAL: {
            const uint32_t target = pc_ + imm;
            if (!jump_to(target)) return raise(cause::kInstrAddrMisaligned, target);
            write_rd(d.rd, pc_ + 4);
            break;
        }
        case Op::JALR: {
            // 目標先算好（用的是 rs1 的舊值），再寫 rd：rd 和 rs1 可能是同一個暫存器。
            const uint32_t target = (a + imm) & ~1u;  // 規格：最低位元清成 0
            if (!jump_to(target)) return raise(cause::kInstrAddrMisaligned, target);
            write_rd(d.rd, pc_ + 4);
            break;
        }

        case Op::BEQ:
        case Op::BNE:
        case Op::BLT:
        case Op::BGE:
        case Op::BLTU:
        case Op::BGEU: {
            bool taken = false;
            switch (d.op) {
                case Op::BEQ: taken = a == b; break;
                case Op::BNE: taken = a != b; break;
                case Op::BLT: taken = as_signed(a) < as_signed(b); break;
                case Op::BGE: taken = as_signed(a) >= as_signed(b); break;
                case Op::BLTU: taken = a < b; break;
                default: taken = a >= b; break;  // BGEU
            }
            if (taken && !jump_to(pc_ + imm)) return raise(cause::kInstrAddrMisaligned, pc_ + imm);
            break;
        }

        case Op::LB:
        case Op::LH:
        case Op::LW:
        case Op::LBU:
        case Op::LHU: {
            const uint32_t addr = a + imm;
            const unsigned size = access_size(d.op);
            if (addr % size != 0) return raise(cause::kLoadAddrMisaligned, addr);
            uint32_t v = 0;
            if (bus_.read(addr, size, v) != MemResult::Ok)
                return raise(cause::kLoadAccessFault, addr);
            // 匯流排只給「零延伸」的位元組；要不要補符號位是指令的事，所以在 Hart 做。
            if (d.op == Op::LB) v = sext8(v);
            if (d.op == Op::LH) v = sext16(v);
            commit_.mem = Commit::Mem::Load;
            commit_.mem_addr = addr;
            commit_.mem_size = static_cast<uint8_t>(size);
            write_rd(d.rd, v);
            break;
        }

        case Op::SB:
        case Op::SH:
        case Op::SW: {
            const uint32_t addr = a + imm;
            const unsigned size = access_size(d.op);
            if (addr % size != 0) return raise(cause::kStoreAddrMisaligned, addr);
            if (bus_.write(addr, size, b) != MemResult::Ok)
                return raise(cause::kStoreAccessFault, addr);
            commit_.mem = Commit::Mem::Store;
            commit_.mem_addr = addr;
            commit_.mem_size = static_cast<uint8_t>(size);
            commit_.mem_value = size == 4 ? b : b & ((1u << (8 * size)) - 1);  // 只有寫進去的位元組
            break;
        }

        case Op::ADDI: write_rd(d.rd, a + imm); break;
        case Op::SLTI: write_rd(d.rd, as_signed(a) < as_signed(imm) ? 1 : 0); break;
        case Op::SLTIU: write_rd(d.rd, a < imm ? 1 : 0); break;  // imm 已符號延伸，再當無號數比
        case Op::XORI: write_rd(d.rd, a ^ imm); break;
        case Op::ORI: write_rd(d.rd, a | imm); break;
        case Op::ANDI: write_rd(d.rd, a & imm); break;
        case Op::SLLI: write_rd(d.rd, a << imm); break;  // 解碼器保證 shamt 在 0..31
        case Op::SRLI: write_rd(d.rd, a >> imm); break;
        case Op::SRAI: write_rd(d.rd, static_cast<uint32_t>(as_signed(a) >> imm)); break;

        case Op::ADD: write_rd(d.rd, a + b); break;
        case Op::SUB: write_rd(d.rd, a - b); break;
        case Op::SLL: write_rd(d.rd, a << (b & 31)); break;  // 移位量只看低 5 位元
        case Op::SLT: write_rd(d.rd, as_signed(a) < as_signed(b) ? 1 : 0); break;
        case Op::SLTU: write_rd(d.rd, a < b ? 1 : 0); break;
        case Op::XOR: write_rd(d.rd, a ^ b); break;
        case Op::SRL: write_rd(d.rd, a >> (b & 31)); break;
        case Op::SRA: write_rd(d.rd, static_cast<uint32_t>(as_signed(a) >> (b & 31))); break;
        case Op::OR: write_rd(d.rd, a | b); break;
        case Op::AND: write_rd(d.rd, a & b); break;

        case Op::FENCE:
        case Op::FENCE_I: break;  // 單一 hart、沒有快取：記憶體順序本來就是程式順序

        case Op::ECALL: return raise(cause::kEcallFromM, 0);
        case Op::EBREAK: return raise(cause::kBreakpoint, pc_);
        case Op::MRET:
            next = leave_trap(csrs_);
            record_csr(csr::kMstatus);
            record_csr(csr::kMstatush);  // Spike 在 mret 時也印 mstatush（RV32 的 mstatus 高半部）
            break;

        // 等中斷。看的是 mie & mip，不看 mstatus.MIE：關著中斷也叫得醒（只是不進 trap）。
        case Op::WFI:
            waiting_ = pending == 0;
            if (waiting_) {
                csrs_.discard();  // 沒有退休：PC 不動，下一步再看一次
                StepResult r;
                r.waiting = true;
                return r;
            }
            break;

        case Op::CSRRW:
        case Op::CSRRS:
        case Op::CSRRC:
        case Op::CSRRWI:
        case Op::CSRRSI:
        case Op::CSRRCI:
            if (!exec_csr(d, a)) return raise(cause::kIllegalInstr, insn);
            break;

        // M 擴充。乘法：低 32 位元不分有號無號；高 32 位元要 64 位元的乘積，三種差在運算元怎麼延伸。
        case Op::MUL: write_rd(d.rd, a * b); break;
        case Op::MULH: write_rd(d.rd, hi32(sext64(a) * sext64(b))); break;
        case Op::MULHSU: write_rd(d.rd, hi32(sext64(a) * static_cast<int64_t>(b))); break;
        case Op::MULHU:
            write_rd(d.rd, hi32(static_cast<int64_t>(uint64_t{a} * uint64_t{b})));
            break;
        // 除法：規格的表，除以 0 與有號溢位都不例外。特殊情形要在除之前擋下：
        // C++ 的除以 0 與 INT32_MIN / -1 都是未定義行為（x86 上會觸發硬體例外）。
        case Op::DIV:
            if (b == 0)
                write_rd(d.rd, 0xFFFFFFFFu);
            else if (a == kInt32Min && b == 0xFFFFFFFFu)
                write_rd(d.rd, kInt32Min);
            else
                write_rd(d.rd, static_cast<uint32_t>(as_signed(a) / as_signed(b)));
            break;
        case Op::DIVU: write_rd(d.rd, b == 0 ? 0xFFFFFFFFu : a / b); break;
        case Op::REM:
            if (b == 0)
                write_rd(d.rd, a);
            else if (a == kInt32Min && b == 0xFFFFFFFFu)
                write_rd(d.rd, 0);
            else
                write_rd(d.rd, static_cast<uint32_t>(as_signed(a) % as_signed(b)));
            break;
        case Op::REMU: write_rd(d.rd, b == 0 ? a : a % b); break;

        case Op::ILLEGAL: return raise(cause::kIllegalInstr, insn);
    }

    // 4. 沒有例外：這條指令退休（計數器加 1），更新 PC。
    csrs_.retire();
    pc_ = next;
    return {};
}

StepResult Hart::raise(uint32_t c, uint32_t tval) {
    csrs_.discard();                        // 沒有退休：計數器不加
    pc_ = enter_trap(csrs_, pc_, c, tval);  // mepc = 出事的指令，PC 跳到 mtvec
    return {true, c, tval};
}

bool Hart::exec_csr(const Decoded& d, uint32_t rs1_value) {
    const bool imm_form = d.op == Op::CSRRWI || d.op == Op::CSRRSI || d.op == Op::CSRRCI;
    const bool swap = d.op == Op::CSRRW || d.op == Op::CSRRWI;
    const uint32_t src = imm_form ? static_cast<uint32_t>(d.imm) : rs1_value;
    // 「要不要寫」看的是 rs1 欄位（或 zimm）是不是 0，不是它的值：csrrs t0, mhartid, t1 即使
    // t1 = 0 也算寫入，對唯讀 CSR 是非法指令。CSRRW／CSRRWI 永遠寫。
    const bool writes = swap || (imm_form ? d.imm != 0 : d.rs1 != 0);

    uint32_t old = 0;
    if (!csrs_.read(d.csr, old)) return false;  // 不存在的 CSR
    if (writes) {
        const bool set = d.op == Op::CSRRS || d.op == Op::CSRRSI;
        uint32_t now = old & ~src;                   // CSRRC：把 src 為 1 的位元清掉
        if (set) now = old | src;                    // CSRRS：把 src 為 1 的位元設成 1
        if (swap) now = src;                         // CSRRW：整個換掉
        if (!csrs_.write(d.csr, now)) return false;  // 唯讀
        if (!csrs_.is_constant(d.csr)) record_csr(d.csr);
    }
    write_rd(d.rd, old);  // 先寫 CSR 再寫 rd：失敗時 rd 不動
    return true;
}

}  // namespace bitexact
