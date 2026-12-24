// 分支預測（docs/cpu-timing-spec.md 4.6）：IF 抓到一條跳躍時，猜接下來要從哪裡抓。
//
// 三種作法：不預測；BHT（猜跳不跳，目標要到 ID 才算得出來）；BHT 加 BTB（IF 就知道跳去哪）。
// 這裡只有表與規則；猜錯要付幾個週期由管線模型（pipeline.h）決定。
#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "bitexact/decode.h"

namespace bitexact {

// 2 位元飽和計數器：0、1 猜不跳，2、3 猜跳。要連續錯兩次才會改變主意。
class TwoBitCounter {
  public:
    bool taken() const { return value_ >= 2; }
    void update(bool taken) {
        if (taken && value_ < 3) ++value_;
        if (!taken && value_ > 0) --value_;
    }
    unsigned value() const { return value_; }

  private:
    uint8_t value_ = 1;  // 開機時：弱的不跳
};

// 猜的結果。at_if：IF 接著抓哪裡；at_id：這條到 ID 之後改抓哪裡（沒有要改就和 at_if 相同）。
struct Guess {
    uint32_t at_if = 0;
    uint32_t at_id = 0;
};

class BranchPredictor {
  public:
    virtual ~BranchPredictor() = default;
    // d 是位址 pc 的跳躍指令（分支、jal、jalr）。
    virtual Guess guess(uint32_t pc, const Decoded& d) const = 0;
    // 在 EX 知道答案之後：下一條真的在 next。
    virtual void update(uint32_t pc, const Decoded& d, uint32_t next) = 0;
};

enum class PredictorKind : uint8_t { None, Bht, Btb };
inline constexpr size_t kBhtEntries = 256;  // 用 pc 的 [9:2] 選，沒有 tag：不同的分支可能撞在同一格
inline constexpr size_t kBtbEntries = 64;   // 用 pc 的 [7:2] 選，有 tag：撞到的時候後來的蓋掉先來的

std::unique_ptr<BranchPredictor> make_predictor(PredictorKind kind);

bool is_branch(Op op);  // 六條條件分支
bool is_jump(Op op);    // 條件分支、jal、jalr

}  // namespace bitexact
