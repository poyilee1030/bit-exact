// Hart（hardware thread）：一個 RV32I 的執行核心。暫存器檔 x0–x31、PC，以及 step()。
//
// 依據：RISC-V 非特權規格第 2 章（RV32I 的指令語意）、特權規格的例外編號表（mcause）。
// 這一步（Step 4）只「回報」例外，不跳到例外處理程式：trap 的實作在 Step 5。
#pragma once

#include <array>
#include <cstdint>

#include "bitexact/bus.h"
#include "bitexact/decode.h"

namespace bitexact {

// 例外的原因編號（特權規格表 3.6 的 mcause，Exception Code）。
namespace cause {
constexpr uint32_t kInstrAddrMisaligned = 0;
constexpr uint32_t kInstrAccessFault = 1;
constexpr uint32_t kIllegalInstr = 2;
constexpr uint32_t kBreakpoint = 3;
constexpr uint32_t kLoadAddrMisaligned = 4;
constexpr uint32_t kLoadAccessFault = 5;
constexpr uint32_t kStoreAddrMisaligned = 6;
constexpr uint32_t kStoreAccessFault = 7;
constexpr uint32_t kEcallFromM = 11;
}  // namespace cause

// step() 的結果。發生例外時 trapped = true，暫存器與記憶體都沒有被這條指令改動，PC 也還停在它身上。
struct StepResult {
    bool trapped = false;
    uint32_t cause = 0;  // cause:: 裡的編號
    uint32_t tval = 0;  // 附帶的值：出錯的位址、非法的指令字…（之後寫進 mtval）
};

class Hart {
  public:
    explicit Hart(Bus& bus, uint32_t reset_pc = 0x80000000u);

    // 執行一條指令：取指令 → 解碼 → 執行 → 更新 PC。
    StepResult step();

    // i 超過 31 時丟 std::out_of_range（呼叫端的程式錯誤）。
    uint32_t reg(unsigned i) const { return x_.at(i); }
    void set_reg(unsigned i, uint32_t value);  // 寫 x0 會被丟掉，和指令寫回一樣
    uint32_t pc() const { return pc_; }
    void set_pc(uint32_t pc) { pc_ = pc; }

  private:
    void write_rd(uint8_t rd, uint32_t value);  // 全模擬器唯一丟掉 x0 寫入的地方

    Bus& bus_;
    std::array<uint32_t, 32> x_{};  // {} 讓 32 個暫存器都從 0 開始
    uint32_t pc_;
};

}  // namespace bitexact
