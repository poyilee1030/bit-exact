#include "bitexact/branch_predictor.h"

namespace bitexact {

bool is_branch(Op op) {
    return op == Op::BEQ || op == Op::BNE || op == Op::BLT || op == Op::BGE || op == Op::BLTU || op == Op::BGEU;
}
bool is_jump(Op op) { return is_branch(op) || op == Op::JAL || op == Op::JALR; }

namespace {

// 一律猜不跳。
class NotTaken : public BranchPredictor {
  public:
    Guess guess(uint32_t pc, const Decoded&) const override { return {pc + 4, pc + 4}; }
    void update(uint32_t, const Decoded&, uint32_t) override {}
};

// 猜跳不跳。目標 = pc + 立即數，要等 ID 解碼完才知道；jalr 的目標在暫存器裡，ID 也不知道。
class Bht : public BranchPredictor {
  public:
    Guess guess(uint32_t pc, const Decoded& d) const override {
        const bool taken = d.op == Op::JAL || (is_branch(d.op) && counter(pc).taken());
        return {pc + 4, taken ? pc + static_cast<uint32_t>(d.imm) : pc + 4};
    }
    void update(uint32_t pc, const Decoded& d, uint32_t next) override {
        if (is_branch(d.op)) table_[index(pc)].update(next != pc + 4);
    }
    const TwoBitCounter& counter(uint32_t pc) const { return table_[index(pc)]; }

  private:
    static size_t index(uint32_t pc) { return pc / 4 % kBhtEntries; }
    std::array<TwoBitCounter, kBhtEntries> table_{};
};

// BHT 再加一張目標的表：查到了，IF 就能直接從目標抓。
class Btb : public BranchPredictor {
  public:
    Guess guess(uint32_t pc, const Decoded& d) const override {
        const Entry& e = table_[index(pc)];
        const bool hit = e.valid && e.pc == pc;
        const bool taken = hit && (!is_branch(d.op) || bht_.counter(pc).taken());
        const uint32_t to = taken ? e.target : pc + 4;
        return {to, to};
    }
    void update(uint32_t pc, const Decoded& d, uint32_t next) override {
        bht_.update(pc, d, next);
        if (next != pc + 4) table_[index(pc)] = {pc, next, true};  // 只記跳過的
    }

  private:
    struct Entry {
        uint32_t pc = 0, target = 0;
        bool valid = false;
    };
    static size_t index(uint32_t pc) { return pc / 4 % kBtbEntries; }
    std::array<Entry, kBtbEntries> table_{};
    Bht bht_;
};

}  // namespace

std::unique_ptr<BranchPredictor> make_predictor(PredictorKind kind) {
    switch (kind) {
        case PredictorKind::Bht: return std::make_unique<Bht>();
        case PredictorKind::Btb: return std::make_unique<Btb>();
        case PredictorKind::None: break;
    }
    return std::make_unique<NotTaken>();
}

}  // namespace bitexact
