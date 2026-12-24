// CSR（Control and Status Register）：M-mode 用到的那幾個。
//
// 依據：RISC-V 特權規格（Machine-Level ISA）的 CSR 表與各 CSR 的欄位說明。
// 只做 M-mode：沒有 S／U-mode、沒有虛擬記憶體；PMP 只存值不檢查（D15）。
// 三種中斷（Step 18、35）：mip 的 MEIP、MSIP、MTIP 都由外面的裝置拉住，mie 的對應位元與 mstatus.MIE 決定要不要進 trap。
#pragma once

#include <array>
#include <cstdint>

namespace bitexact {

// CSR 位址（特權規格的 CSR 表）。位址的 [11:10] 是 11 表示唯讀。
namespace csr {
constexpr uint16_t kMstatus = 0x300;
constexpr uint16_t kMstatush = 0x310;  // RV32：mstatus 的高 32 位元（這個模型全部固定 0）
constexpr uint16_t kMcountinhibit = 0x320;
constexpr uint16_t kMisa = 0x301;
constexpr uint16_t kMie = 0x304;
constexpr uint16_t kMip = 0x344;
constexpr uint16_t kMtvec = 0x305;
constexpr uint16_t kMscratch = 0x340;
constexpr uint16_t kMepc = 0x341;
constexpr uint16_t kMcause = 0x342;
constexpr uint16_t kMtval = 0x343;
constexpr uint16_t kMcycle = 0xB00;
constexpr uint16_t kMinstret = 0xB02;
constexpr uint16_t kMcycleh = 0xB80;
constexpr uint16_t kMinstreth = 0xB82;
constexpr uint16_t kCycle = 0xC00;  // Zicntr：使用者層的唯讀別名
constexpr uint16_t kTime = 0xC01;  // CLINT 的 mtime
constexpr uint16_t kInstret = 0xC02;
constexpr uint16_t kCycleh = 0xC80;
constexpr uint16_t kTimeh = 0xC81;
constexpr uint16_t kInstreth = 0xC82;
constexpr uint16_t kTselect = 0x7A0;  // Sdtrig（debug trigger）：只做「沒有 trigger」的最小形式
constexpr uint16_t kTdata1 = 0x7A1;
constexpr uint16_t kTdata2 = 0x7A2;
constexpr uint16_t kPmpcfg0 = 0x3A0;  // PMP：pmpcfg0–3、pmpaddr0–15（16 個項目）
constexpr uint16_t kPmpaddr0 = 0x3B0;
constexpr uint16_t kMvendorid = 0xF11;
constexpr uint16_t kMarchid = 0xF12;
constexpr uint16_t kMimpid = 0xF13;
constexpr uint16_t kMhartid = 0xF14;
}  // namespace csr

// mstatus 裡用到的欄位。
namespace mcountinhibit {
constexpr uint32_t kCy = 1u << 0;  // 停 mcycle
constexpr uint32_t kIr = 1u << 2;  // 停 minstret
}  // namespace mcountinhibit

namespace mstatus {
constexpr uint32_t kMie = 1u << 3;   // M-mode 全域中斷致能
constexpr uint32_t kMpie = 1u << 7;  // 進 trap 前的 MIE
constexpr uint32_t kMpp = 3u << 11;  // 進 trap 前的特權等級；只有 M-mode，固定是 11
}  // namespace mstatus

// mie／mip 的位元（兩個 CSR 位置相同）。
namespace mip {
constexpr uint32_t kMsip = 1u << 3;   // 軟體中斷（mie 裡叫 MSIE）
constexpr uint32_t kMtip = 1u << 7;   // 計時器中斷（MTIE）
constexpr uint32_t kMeip = 1u << 11;  // 機器模式外部中斷（mie 裡同一個位元叫 MEIE）
}  // namespace mip

class CsrFile {
  public:
    // 讀：不存在的 CSR 回傳 false（Hart 把它變成非法指令，不能默默讀成 0）。
    bool read(uint16_t addr, uint32_t& value) const;
    // 寫：不存在或唯讀回傳 false。寫進去的值照每個 CSR 的規則合法化（WARL：寫任意值、讀回合法值）。
    bool write(uint16_t addr, uint32_t value);
    // 寫入不會改變任何狀態的 CSR（常數）。逐指令紀錄不印對它們的寫入，和 Spike 一樣。
    bool is_constant(uint16_t addr) const;

    // 一條指令開始時呼叫：清掉「這條指令寫過計數器」的紀錄。
    // 在兩條指令之間從外面寫的計數器（載入器、差分比對）不算任何指令寫的，下一條照常加 1。
    // mcountinhibit 在這時候取樣：寫 mcountinhibit 的那條指令自己照舊值計數，下一條起才生效。
    void begin_instruction() {
        wrote_mcycle_ = wrote_minstret_ = false;
        inhibit_now_ = mcountinhibit_;
    }
    // 一條指令退休（沒有例外地做完）時呼叫：mcycle、minstret 各加 1。
    // 這條指令自己寫了某個計數器的話，那個計數器這次不加（寫進去的值優先）。
    void retire();
    // 這條指令發生例外時呼叫：沒有退休，計數器不加，「這條指令寫過」的紀錄清掉。
    void discard();

    // trap 的進出直接改這幾個欄位（trap.cpp），所以給 trap.cpp 用的存取函式。
    uint32_t mstatus() const { return mstatus_; }
    void set_mstatus(uint32_t v);
    uint32_t mtvec() const { return mtvec_; }
    uint32_t mepc() const { return mepc_; }
    void set_mepc(uint32_t v) { mepc_ = v & ~3u; }
    void set_mcause(uint32_t v) { mcause_ = v; }
    void set_mtval(uint32_t v) { mtval_ = v; }
    uint32_t mie() const { return mie_; }
    // mip 的三個待決位元：裝置的中斷線（位準），軟體寫 mip 改不了。bits 只留 MSIP、MTIP、MEIP。
    void set_mip(uint32_t bits) { mip_ = bits & (mip::kMsip | mip::kMtip | mip::kMeip); }
    uint32_t mip() const { return mip_; }
    // time、timeh 讀到的值（CLINT 的 mtime）。
    void set_time(uint64_t t) { time_ = t; }

  private:
    uint32_t mstatus_ = mstatus::kMpp;
    uint32_t mie_ = 0;
    uint32_t mip_ = 0;
    uint64_t time_ = 0;
    uint32_t mtvec_ = 0;
    uint32_t mscratch_ = 0;
    uint32_t mepc_ = 0;
    uint32_t mcause_ = 0;
    uint32_t mtval_ = 0;
    uint64_t mcycle_ = 0;
    uint64_t minstret_ = 0;
    std::array<uint32_t, 4> pmpcfg_{};
    std::array<uint32_t, 16> pmpaddr_{};
    uint32_t mcountinhibit_ = 0;
    uint32_t inhibit_now_ = 0;  // 這條指令開始時的 mcountinhibit
    bool wrote_mcycle_ = false;
    bool wrote_minstret_ = false;
};

}  // namespace bitexact
