// CLINT（Core-Local Interruptor）：計時器與軟體中斷，每個核心旁邊的那個小裝置（Step 35）。
//
// 依據：特權規格的 mtime／mtimecmp／msip；位址和 Spike 的 riscv/clint.cc 相同（基底 0x02000000 由 System 決定）。
//   0x0000  msip      bit 0 = 1 就拉起軟體中斷（mip.MSIP）
//   0x4000  mtimecmp  64 位元。mtime ≥ mtimecmp 時拉起計時器中斷（mip.MTIP）；沒有「清除」的位元，把它設到未來就放開
//   0xBFF8  mtime     64 位元，每一步加 1
// 用過 STM32 的話，mtime 加 mtimecmp 就是那顆 SysTick。
#pragma once

#include <cstdint>

#include "bitexact/device.h"

namespace bitexact {

class Clint : public Device {
  public:
    static constexpr uint32_t kMsip = 0x0;
    static constexpr uint32_t kMtimecmp = 0x4000;
    static constexpr uint32_t kMtime = 0xBFF8;

    uint32_t size() const override { return 0xC000; }
    // 只接受 4 位元組、對齊的存取；沒有暫存器的位移是存取錯誤（和「讀到 0」相比，寫錯位址看得出來）。
    MemResult read(uint32_t offset, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t offset, unsigned size, uint32_t value) override;

    // 過了一步：mtime 加 1。
    void tick() { ++mtime_; }
    uint64_t mtime() const { return mtime_; }
    void set_mtime(uint64_t v) { mtime_ = v; }  // TLM 平台用時間算，不是一步一步加（tlm/clint_tlm.h，Step 41）
    uint64_t mtimecmp() const { return mtimecmp_; }
    bool timer_irq() const { return mtime_ >= mtimecmp_; }
    bool software_irq() const { return msip_; }

  private:
    uint64_t mtime_ = 0;
    uint64_t mtimecmp_ = 0;  // 和 Spike 一樣從 0 開始：開機時 MTIP 就是 1，打開 MTIE 之前要先設好
    bool msip_ = false;
};

}  // namespace bitexact
