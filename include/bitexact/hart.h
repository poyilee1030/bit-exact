// Hart（hardware thread）：一個 RV32I 的執行核心。暫存器檔 x0–x31、PC，以及 step()。
//
// 依據：RISC-V 非特權規格第 2 章（RV32I 的指令語意）、特權規格的例外編號表（mcause）。
// 例外發生時照特權規格進入 trap（trap.h）：存下 mepc、mcause、mtval，跳到 mtvec（Step 5 起）。
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "bitexact/bus.h"
#include "bitexact/csr.h"
#include "bitexact/decode.h"
#include "bitexact/trace.h"
#include "bitexact/trap.h"

namespace bitexact {

// step() 的結果。發生例外時 trapped = true：出事的指令沒有改動任何暫存器與記憶體，
// PC 已經跳到 mtvec，mepc 指向出事的指令。cause、tval 和寫進 mcause、mtval 的值相同。
struct StepResult {
    bool trapped = false;
    uint32_t cause = 0;  // cause:: 裡的編號
    uint32_t tval = 0;  // 附帶的值：出錯的位址、非法的指令字…（之後寫進 mtval）
    bool waiting = false;  // 停在 wfi：這一步什麼都沒做，也沒有退休（Step 35）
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
    CsrFile& csrs() { return csrs_; }
    const CsrFile& csrs() const { return csrs_; }
    void set_pc(uint32_t pc) { pc_ = pc; }
    // 三條中斷線（mip 的 MSIP、MTIP、MEIP）。位準訊號：裝置拉住就一直在，直到裝置放開。
    void set_interrupts(uint32_t mip_bits) { csrs_.set_mip(mip_bits); }
    void set_external_interrupt(bool on) { set_interrupts((csrs_.mip() & ~mip::kMeip) | (on ? mip::kMeip : 0)); }
    // 上一次 step() 退休的指令改了什麼（逐指令紀錄用）。上一步發生例外時內容沒有意義。
    const Commit& last_commit() const { return commit_; }

    // 解碼快取（Step 10）：預設開著。關掉只是為了測試「開與關結果完全相同」。
    void set_decode_cache(bool on);
    uint64_t decode_cache_hits() const { return dcache_hits_; }
    uint64_t decode_cache_misses() const { return dcache_misses_; }
    static constexpr uint32_t kDecodeCacheEntries = 4096;  // 2 的次方：用 PC 的位元直接當索引

  private:
    void write_rd(uint8_t rd, uint32_t value);  // 全模擬器唯一丟掉 x0 寫入的地方
    // 把 CSR addr 寫完之後的值記進這條指令的紀錄。
    void record_csr(uint16_t addr);
    // 進入 trap，回傳給 step() 的結果。
    StepResult raise(uint32_t cause, uint32_t tval);
    // 執行 Zicsr 的 6 條指令；CSR 不存在或唯讀時回傳 false（呼叫端報非法指令）。
    bool exec_csr(const Decoded& d, uint32_t rs1_value);

    Bus& bus_;
    CsrFile csrs_;
    std::array<uint32_t, 32> x_{};  // {} 讓 32 個暫存器都從 0 開始
    uint32_t pc_;
    Commit commit_;
    bool waiting_ = false;  // 上一步停在 wfi

    struct DecodeCacheEntry {
        uint32_t key = 0;  // 指令字
        bool valid = false;
        Decoded d;
    };
    const Decoded& cached_decode(uint32_t insn);
    bool dcache_on_ = true;
    std::vector<DecodeCacheEntry> dcache_ = std::vector<DecodeCacheEntry>(kDecodeCacheEntries);
    uint64_t dcache_hits_ = 0;
    uint64_t dcache_misses_ = 0;
};

}  // namespace bitexact
