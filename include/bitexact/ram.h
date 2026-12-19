// RAM 裝置：一塊位元組陣列，小端序。
#pragma once

#include <cstdint>
#include <vector>

#include "bitexact/device.h"

namespace bitexact {

class Ram : public Device {
  public:
    explicit Ram(uint32_t size);

    uint32_t size() const override;
    MemResult read(uint32_t offset, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t offset, unsigned size, uint32_t value) override;

    // 把一段位元組直接放進 RAM（載入程式用）。超出範圍時丟 std::out_of_range。
    void load(uint32_t offset, const std::vector<uint8_t>& bytes);

  private:
    std::vector<uint8_t> bytes_;
};

}  // namespace bitexact
