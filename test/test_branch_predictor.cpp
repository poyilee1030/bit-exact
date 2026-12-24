// 分支預測器（Step 34）：表與規則。管線要付幾個週期在 test_pipeline.cpp。
#include <gtest/gtest.h>

#include "bitexact/branch_predictor.h"

using namespace bitexact;

namespace {

constexpr uint32_t kPc = 0x80000100;
const Decoded kLoopBranch = decode(0xfe209ce3);  // bne x1, x2, -8
const Decoded kJal = decode(0x0100006f);         // jal x0, +16
const Decoded kRet = decode(0x00008067);         // jalr x0, 0(x1)

TEST(TwoBitCounter, EveryTransition) {
    // 從每一個狀態出發，跳、不跳各走一步
    const auto at = [](unsigned v) {
        TwoBitCounter c;  // 從 1 開始
        if (v == 0) c.update(false);
        for (unsigned i = 1; i < v; ++i) c.update(true);
        EXPECT_EQ(c.value(), v);
        return c;
    };
    const unsigned up[4] = {1, 2, 3, 3}, down[4] = {0, 0, 1, 2};
    for (unsigned v = 0; v < 4; ++v) {
        TwoBitCounter a = at(v), b = at(v);
        a.update(true), b.update(false);
        EXPECT_EQ(a.value(), up[v]);
        EXPECT_EQ(b.value(), down[v]);
        EXPECT_EQ(at(v).taken(), v >= 2);
    }
}

// 一個迴圈：分支跳 rounds - 1 次、最後一次不跳；跑 times 遍。回傳猜錯幾次（目標或方向不對）。
int misses(BranchPredictor& p, int rounds, int times) {
    int n = 0;
    for (int t = 0; t < times; ++t)
        for (int r = 1; r <= rounds; ++r) {
            const uint32_t next = r < rounds ? kPc - 8 : kPc + 4;
            n += p.guess(kPc, kLoopBranch).at_id != next;
            p.update(kPc, kLoopBranch, next);
        }
    return n;
}
TEST(BranchPredictor, TenRoundLoopTwice) {
    // 不預測：每次跳都錯，9 × 2。
    EXPECT_EQ(misses(*make_predictor(PredictorKind::None), 10, 2), 18);
    // 2 位元：第一遍開頭錯 1 次（從「弱的不跳」開始）、結尾錯 1 次；第二遍只有結尾錯。
    EXPECT_EQ(misses(*make_predictor(PredictorKind::Bht), 10, 2), 3);
    EXPECT_EQ(misses(*make_predictor(PredictorKind::Btb), 10, 2), 3);
}

TEST(BranchPredictor, BhtKnowsTheTargetOnlyInId) {
    const auto p = make_predictor(PredictorKind::Bht);
    p->update(kPc, kLoopBranch, kPc - 8);
    const Guess g = p->guess(kPc, kLoopBranch);
    EXPECT_EQ(g.at_if, kPc + 4);
    EXPECT_EQ(g.at_id, kPc - 8);
    EXPECT_EQ(p->guess(kPc, kJal).at_id, kPc + 16) << "jal 一定跳，不看計數器";
    EXPECT_EQ(p->guess(kPc, kRet).at_id, kPc + 4) << "jalr 的目標在暫存器裡，ID 算不出來";
}

TEST(BranchPredictor, BtbKnowsTheTargetInIf) {
    const auto p = make_predictor(PredictorKind::Btb);
    EXPECT_EQ(p->guess(kPc, kRet).at_if, kPc + 4) << "沒見過";
    p->update(kPc, kRet, 0x80000500);
    EXPECT_EQ(p->guess(kPc, kRet).at_if, 0x80000500u) << "上次去哪，這次就猜哪";
    EXPECT_EQ(p->guess(kPc, kRet).at_id, 0x80000500u);
    p->update(kPc, kRet, 0x80000700);
    EXPECT_EQ(p->guess(kPc, kRet).at_if, 0x80000700u);
}

TEST(BranchPredictor, BtbHitStillAsksTheCounter) {
    const auto p = make_predictor(PredictorKind::Btb);
    p->update(kPc, kLoopBranch, kPc - 8);  // 計數器 2，表裡有目標
    EXPECT_EQ(p->guess(kPc, kLoopBranch).at_if, kPc - 8);
    p->update(kPc, kLoopBranch, kPc + 4);  // 計數器 1：目標還在，但是猜不跳
    EXPECT_EQ(p->guess(kPc, kLoopBranch).at_if, kPc + 4);
}

TEST(BranchPredictor, TwoBranchesInTheSameSlot) {
    const uint32_t far = kPc + 4 * kBhtEntries;  // BHT 同一格；BTB 也同一格，但是 tag 不同
    const auto bht = make_predictor(PredictorKind::Bht);
    bht->update(kPc, kLoopBranch, kPc - 8);
    EXPECT_EQ(bht->guess(far, kLoopBranch).at_id, far - 8) << "沒有 tag：別人的紀錄也拿來用";
    EXPECT_EQ(bht->guess(kPc + 4, kLoopBranch).at_id, kPc + 8) << "隔壁那一格不受影響";

    const auto btb = make_predictor(PredictorKind::Btb);
    btb->update(kPc, kJal, kPc + 16);
    EXPECT_EQ(btb->guess(far, kJal).at_if, far + 4) << "有 tag：認得不是自己的";
    btb->update(far, kJal, far + 16);  // 蓋掉
    EXPECT_EQ(btb->guess(kPc, kJal).at_if, kPc + 4);
    EXPECT_EQ(btb->guess(far, kJal).at_if, far + 16);
}

TEST(BranchPredictor, WhichInstructionsAreJumps) {
    EXPECT_TRUE(is_branch(kLoopBranch.op) && is_jump(kLoopBranch.op));
    for (const Decoded& d : {kJal, kRet}) EXPECT_TRUE(is_jump(d.op) && !is_branch(d.op));
    for (Op op : {Op::ADD, Op::LW, Op::MRET, Op::ECALL}) EXPECT_FALSE(is_jump(op) || is_branch(op));
}

}  // namespace
