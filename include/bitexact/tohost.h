// tohost：程式在模擬器上「回報結果、要求結束」的裝置。
//
// 依據：riscv-tests 的 env/p/riscv_test.h（RVTEST_PASS／RVTEST_FAIL 與 write_tohost）與 Spike 的 HTIF。
// 程式把一個 32 位元的值寫到 tohost：
//   1             → 通過
//   (n << 1) | 1  → 失敗於第 n 項（n ≥ 1）
//   最低位元是 0、不是 0 → Spike 當成「代理系統呼叫」的指標；這裡不支援，回報「不支援」並停下
// tohost 本身是 64 位元（riscv-tests 寫完低 32 位元再寫高 32 位元的 0），所以佔 8 個位元組。
#pragma once

#include <cstdint>

#include "bitexact/device.h"

namespace bitexact {

class ToHost : public Device {
  public:
    enum class State : uint8_t { Running, Passed, Failed, Unsupported };

    uint32_t size() const override { return 8; }
    MemResult read(uint32_t offset, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t offset, unsigned size, uint32_t value) override;

    State state() const { return state_; }
    bool done() const { return state_ != State::Running; }
    uint32_t value() const { return value_; }             // 最後一次寫進低 32 位元的值
    uint32_t test_number() const { return value_ >> 1; }  // Failed 時是失敗的項目編號

  private:
    uint32_t value_ = 0;
    uint32_t high_ = 0;
    State state_ = State::Running;
};

}  // namespace bitexact
