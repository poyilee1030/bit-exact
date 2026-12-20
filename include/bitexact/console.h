// Console：韌體印字的裝置。暫存器照 Spike 的 ns16550 UART，寫 THR 一個位元組就輸出一個字元。
#pragma once

#include <cstdint>
#include <cstdio>
#include <deque>

#include "bitexact/device.h"

namespace bitexact {

class Console : public Device {
  public:
    explicit Console(std::FILE* out) : out_(out) {}
    // 和 Spike 一樣佔一整頁；只看位址的低 3 位元，8 個暫存器在頁裡重複出現。
    uint32_t size() const override { return 0x1000; }
    MemResult read(uint32_t offset, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t offset, unsigned size, uint32_t value) override;

  private:
    uint8_t iir() const;
    std::FILE* out_;
    // 初值照 Spike 的 ns16550_t 建構子。
    uint8_t ier_ = 0;
    uint8_t lcr_ = 0;
    uint8_t mcr_ = 0x08;  // OUT2
    uint8_t scr_ = 0;
    uint8_t dll_ = 0x0C;
    uint8_t dlm_ = 0;
    std::deque<uint8_t> rx_;  // 只有 loopback 會放東西進來（模型沒有輸入）
};

}  // namespace bitexact
