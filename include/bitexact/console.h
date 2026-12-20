// Console：韌體印字的裝置。寫一個位元組到偏移 0 就輸出一個字元。
#pragma once

#include <cstdint>
#include <cstdio>

#include "bitexact/device.h"

namespace bitexact {

class Console : public Device {
  public:
    explicit Console(std::FILE* out) : out_(out) {}
    uint32_t size() const override { return 8; }
    MemResult read(uint32_t offset, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t offset, unsigned size, uint32_t value) override;

  private:
    std::FILE* out_;
};

}  // namespace bitexact
