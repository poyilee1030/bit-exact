// 五級管線的週期模型（Step 32）。標準答案是手畫的例子 test/vectors/pipeline_cases.txt。
#include <gtest/gtest.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "bitexact/pipeline.h"

using namespace bitexact;

namespace {

struct Case {
    std::string name, forwarding = "on";
    PipelineConfig config;
    std::vector<PipelineModel::Record> rows;
    PipelineStats total;
};

std::vector<Case> load_cases() {
    std::ifstream f(BITEXACT_VECTOR_DIR "/pipeline_cases.txt");
    std::vector<Case> out;
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string word;
        if (!(in >> word) || word[0] == '#' || word == "note") continue;
        if (word == "case") {
            Case c;
            in >> c.name;
            for (std::string o; in >> o;) {
                if (o.rfind("forwarding=", 0) == 0)
                    c.forwarding = o.substr(11);
                else if (o == "predictor=none" || o == "predictor=bht" || o == "predictor=btb")
                    c.config.predictor = o.back() == 'e' ? PredictorKind::None : o.back() == 't' ? PredictorKind::Bht : PredictorKind::Btb;
                else if (o.rfind("mul=", 0) != 0 && o.rfind("div=", 0) != 0)
                    ADD_FAILURE() << "看不懂的選項：" << o;
                else  // mul=3、div=5
                    (o[0] == 'm' ? c.config.mul : c.config.div) = static_cast<unsigned>(std::stoul(o.substr(4)));
            }
            out.push_back(c);
        } else if (word == "total") {
            // total 8 = 4 + 4 + data 0 + control 0 + drain 0 + multi 0
            PipelineStats& s = out.back().total;
            std::string t;
            in >> s.cycles >> t >> s.retired >> t >> t >> t >> t >> s.stalls[0] >> t >> t >> s.stalls[1] >> t >> t >> s.stalls[2] >> t >> t >>
                s.stalls[3];
        } else {
            PipelineModel::Record r;
            r.slot.trap = word == "trap";
            if (r.slot.trap) in >> word;
            r.slot.pc = static_cast<uint32_t>(std::stoul(word, nullptr, 16));
            in >> std::hex >> r.slot.insn >> std::dec;
            for (uint64_t& c : r.at) in >> c;
            EXPECT_TRUE(in) << line;
            out.back().rows.push_back(r);
        }
    }
    return out;
}

struct Result {
    std::vector<PipelineModel::Record> rows;
    PipelineStats stats;
};
constexpr PipelineConfig kPlain{false, 1, 1};  // 沒有 forwarding，乘除法 1 個週期
Result walk(const std::vector<PipelineSlot>& slots, const PipelineConfig& config = kPlain) {
    Result r;
    PipelineModel p(config, [&](const PipelineModel::Record& x) { r.rows.push_back(x); });
    for (const PipelineSlot& s : slots) p.push(s);
    p.finish();
    r.stats = p.stats();
    return r;
}
// 從 0x80000000 起一條接一條
Result walk_words(const std::vector<uint32_t>& words, const PipelineConfig& config = kPlain) {
    std::vector<PipelineSlot> slots;
    for (uint32_t w : words) slots.push_back({0x80000000u + 4 * static_cast<uint32_t>(slots.size()), w, false});
    return walk(slots, config);
}

// 每一個例子；寫 any 的兩種都跑。
void check_cases(bool forwarding, int want) {
    int used = 0;
    for (const Case& c : load_cases()) {
        if (c.forwarding == (forwarding ? "off" : "on")) continue;
        SCOPED_TRACE(c.name);
        ++used;
        std::vector<PipelineSlot> slots;
        for (const auto& r : c.rows) slots.push_back(r.slot);
        PipelineConfig config = c.config;
        config.forwarding = forwarding;
        const Result got = walk(slots, config);
        ASSERT_EQ(got.rows.size(), c.rows.size());
        for (size_t i = 0; i < c.rows.size(); ++i) {
            EXPECT_EQ(got.rows[i].slot.pc, c.rows[i].slot.pc);
            EXPECT_EQ(got.rows[i].at, c.rows[i].at) << "第 " << i + 1 << " 條";
        }
        EXPECT_EQ(got.stats.cycles, c.total.cycles);
        EXPECT_EQ(got.stats.retired, c.total.retired);
        EXPECT_EQ(got.stats.stalls, c.total.stalls);
    }
    EXPECT_EQ(used, want);
}
TEST(Pipeline, HandDrawnCasesWithoutForwarding) { check_cases(false, 9); }
TEST(Pipeline, HandDrawnCasesWithForwarding) { check_cases(true, 16); }

TEST(Pipeline, LoadUseWaitsExactlyOneCycle) {
    const PipelineConfig fwd;
    // lw x1, 0(x2)；中間隔 0、1 條；add x3, x1, x4
    EXPECT_EQ(walk_words({0x00012083, 0x004081b3}, fwd).stats.stall(Stall::Data), 1u);
    EXPECT_EQ(walk_words({0x00012083, 0x00000013, 0x004081b3}, fwd).stats.stall(Stall::Data), 0u);
    EXPECT_EQ(walk_words({0x00012083, 0x00000013, 0x004081b3}, kPlain).stats.stall(Stall::Data), 1u);
}

// 兩條都寫 x1：要等的是比較新的那一條。
TEST(Pipeline, NewestWriterDecides) {
    const PipelineConfig fwd;
    // lw x1；addi x1, x0, 1；add x3, x1, x4：新的那一條是運算，不用等
    EXPECT_EQ(walk_words({0x00012083, 0x00100093, 0x004081b3}, fwd).stats.stall(Stall::Data), 0u);
    // 反過來：新的是載入，等 1 個
    EXPECT_EQ(walk_words({0x00100093, 0x00012083, 0x004081b3}, fwd).stats.stall(Stall::Data), 1u);
}

// 規格 4.3：除法佔住 EX，後面不相依的也過不去；預設的週期數照第 6 節。
TEST(Pipeline, MultiplyAndDivideHoldEx) {
    const PipelineConfig fwd;
    const Result r = walk_words({0x023140b3, 0x00100213, 0x00100293}, fwd);  // div x1,x2,x3；addi x4；addi x5
    EXPECT_EQ(r.rows[0].at, (std::array<uint64_t, 5>{1, 2, 3, 37, 38}));
    EXPECT_EQ(r.rows[1].at, (std::array<uint64_t, 5>{2, 3, 37, 38, 39}));
    EXPECT_EQ(r.rows[2].at, (std::array<uint64_t, 5>{3, 37, 38, 39, 40}));
    EXPECT_EQ(r.stats.stall(Stall::Multi), 33u);
    // 等的時候後面排了好幾條：一條都不能掉
    const Result queue = walk_words({0x023140b3, 0x00100213, 0x00100213, 0x00100213, 0x00100213, 0x00100213}, fwd);
    EXPECT_EQ(queue.rows.size(), 6u);
    EXPECT_EQ(queue.stats.cycles, 6u + 4 + 33);
    // 最後一條是除法：佔住的週期照樣算進去
    const Result last = walk_words({0x00100213, 0x023140b3}, fwd);
    EXPECT_EQ(last.stats.cycles, 2u + 4 + 33);
    EXPECT_EQ(last.stats.stall(Stall::Multi), 33u);
    // 八條都認得：mul mulh mulhsu mulhu 3 個，div divu rem remu 34 個
    for (uint32_t f3 = 0; f3 < 8; ++f3)
        EXPECT_EQ(walk_words({0x023100b3u | f3 << 12}, fwd).stats.cycles, 5u + (f3 < 4 ? 2 : 33)) << f3;
}

// 排空的指令前面是除法：等它寫回，不是只等它離開 EX。
TEST(Pipeline, DrainAfterDivide) {
    const Result r = walk_words({0x023140b3, 0x34009173}, {true, 3, 5});  // div；csrrw
    EXPECT_EQ(r.rows[1].at, (std::array<uint64_t, 5>{2, 3, 10, 11, 12}));
    EXPECT_EQ(r.stats.stall(Stall::Multi), 4u);
    EXPECT_EQ(r.stats.stall(Stall::Drain), 2u);
}

// 猜對、猜錯、只有方向對：各丟幾個週期。迴圈四圈的逐格位置在 pipeline_cases.txt。
TEST(Pipeline, PredictionCostsZeroOneOrTwo) {
    // 兩條 jal 來回跳三圈，中間隔著不相干的指令
    const auto run = [](PredictorKind kind) {
        std::vector<PipelineSlot> slots;
        for (int i = 0; i < 3; ++i) {
            slots.push_back({0x80000000, 0x0080006f, false});  // jal x0, +8
            for (uint32_t k = 0; k < 4; ++k) slots.push_back({0x80000008u + 4 * k, 0x00000013, false});
            slots.push_back({0x80000018, 0xfe9ff06f, false});  // jal x0, -24
        }
        slots.push_back({0x80000000, 0x00000013, false});
        const Result r = walk(slots, {true, 1, 1, kind});
        EXPECT_EQ(r.stats.jumps, 6u);
        EXPECT_EQ(r.stats.stall(Stall::Control), 2 * r.stats.wrong + r.stats.late);
        return std::array<uint64_t, 3>{r.stats.wrong, r.stats.late, r.stats.stall(Stall::Control)};
    };
    using Counts = std::array<uint64_t, 3>;
    EXPECT_EQ(run(PredictorKind::None), (Counts{6, 0, 12}));
    EXPECT_EQ(run(PredictorKind::Bht), (Counts{0, 6, 6}));   // jal 一定跳，每次都到 ID 才知道去哪
    EXPECT_EQ(run(PredictorKind::Btb), (Counts{2, 0, 4}));   // 第一圈兩條都沒見過，之後都對
}

// 表在 EX 更新，下一個週期進 IF 的就看得到：自己跳自己，第一次錯，第二次就對。
TEST(Pipeline, TableIsVisibleOneCycleAfterEx) {
    const std::vector<PipelineSlot> self(4, {0x80000000, 0x0000006f, false});  // jal x0, 0
    std::vector<PipelineSlot> slots = self;
    slots.push_back({0x80000000, 0x00000013, false});
    const Result r = walk(slots, {true, 3, 34, PredictorKind::Btb});
    EXPECT_EQ(r.stats.wrong, 1u);
    EXPECT_EQ(r.stats.cycles, 5u + 4 + 2);
}

// 前一條同類的跳躍還停在 ID 時，新抓的跳躍不能被它打開。
TEST(Pipeline, YoungerJumpWaitsForItself) {
    // mul；jal +8（ID 等乘法，先改抓）；jal +8；addi
    const Result r = walk({{0x80000000, 0x023100b3, false}, {0x80000004, 0x0080006f, false},
                           {0x8000000c, 0x0080006f, false}, {0x80000014, 0x00100213, false}},
                          {true, 5, 5, PredictorKind::Bht});
    EXPECT_EQ(r.rows[1].at, (std::array<uint64_t, 5>{2, 3, 8, 9, 10}));
    EXPECT_EQ(r.rows[2].at, (std::array<uint64_t, 5>{4, 8, 9, 10, 11}));
    EXPECT_EQ(r.rows[3].at, (std::array<uint64_t, 5>{9, 10, 11, 12, 13}));
}

TEST(Pipeline, ZeroCyclesIsRejected) {
    EXPECT_THROW(PipelineModel({true, 0, 34}), std::invalid_argument);
    EXPECT_THROW(PipelineModel({true, 3, 0}), std::invalid_argument);
}

TEST(Pipeline, IndependentInstructionsTakeNPlusFour) {
    for (size_t n : {1u, 2u, 5u, 100u}) {
        const Result r = walk_words(std::vector<uint32_t>(n, 0x00100093));  // addi x1, x0, 1
        EXPECT_EQ(r.stats.cycles, n + 4);
        EXPECT_EQ(r.stats.retired, n);
        EXPECT_EQ(r.rows.size(), n);
    }
}

TEST(Pipeline, NothingAtAll) {
    const Result r = walk({});
    EXPECT_EQ(r.stats.cycles, 0u);
    EXPECT_EQ(r.stats.cpi(), 0.0);
}

// 規格第 3 節的表：看起來像暫存器編號、其實不是的欄位。
TEST(Pipeline, FieldsThatAreNotRegisters) {
    EXPECT_EQ(walk_words({0x00100093, 0x0010c0b7}).stats.cycles, 6u);   // addi x1；lui x1, 0x10c（bit 15–19 = 1）
    EXPECT_EQ(walk_words({0x00100093, 0x00100113}).stats.cycles, 6u);   // addi x1；addi x2, x0, 1（立即數 1 在 rs2 的位置）
    EXPECT_EQ(walk_words({0x00102023, 0x000100b3}).stats.cycles, 6u);   // sw x1, 0(x0) 不寫暫存器；add x1, x2, x0
    EXPECT_EQ(walk_words({0x00100093, 0x0ff0000f}).stats.cycles, 6u);   // addi x1；fence
}

// 停著的時候又碰到新的相依：每一條只等自己的。
TEST(Pipeline, BackToBackDependencies) {
    // addi x1,x0,1; add x1,x1,x1 × 3：每一條都等 2 個
    const Result r = walk_words({0x00100093, 0x001080b3, 0x001080b3, 0x001080b3});
    EXPECT_EQ(r.stats.cycles, 4u + 4 + 6);
    EXPECT_EQ(r.stats.stall(Stall::Data), 6u);
}

TEST(Pipeline, FirstInstructionDrains) {
    const Result r = walk({{0x80000000, 0x30001073, false}, {0x80000004, 0x00100093, false}});  // csrw mstatus, x0
    EXPECT_EQ(r.rows[0].at, (std::array<uint64_t, 5>{1, 2, 3, 4, 5}));
    EXPECT_EQ(r.rows[1].at, (std::array<uint64_t, 5>{6, 7, 8, 9, 10}));
    EXPECT_EQ(r.stats.stall(Stall::Drain), 4u);
}

TEST(Pipeline, StallsAddUpToTheTotal) {
    // 跳躍、相依、排空、例外混在一起
    const Result r = walk({{0x80000000, 0x00100093, false},   // addi x1, x0, 1
                           {0x80000004, 0x00108463, false},   // beq x1, x1, +8（等 2 個，跳）
                           {0x8000000c, 0x34009173, false},   // csrrw x2, mscratch, x1
                           {0x80000010, 0x00210133, false},   // add x2, x2, x2
                           {0x80000014, 0, true},             // 例外
                           {0x80000100, 0x002101b3, false}});  // add x3, x2, x2
    uint64_t sum = r.stats.retired + 4;
    for (uint64_t s : r.stats.stalls) sum += s;
    EXPECT_EQ(r.stats.cycles, sum);
    EXPECT_EQ(r.stats.retired, 5u);
    EXPECT_EQ(r.stats.stall(Stall::Data), 2u);
    EXPECT_EQ(r.stats.stall(Stall::Control), 2u);
    EXPECT_EQ(r.stats.cycles, r.rows.back().at[4]);
}

TEST(Pipeline, ViewLooksLikeTheSpec) {
    const Result r = walk_words({0x00100093, 0x00108133});
    EXPECT_EQ(pipeline_view(r.rows),
              "                     1    2    3    4    5    6    7    8\n"
              "80000000  addi       IF   ID   EX   MEM  WB\n"
              "80000004  add             IF   ID   ID   ID   EX   MEM  WB\n");
}

TEST(Pipeline, FormattedLine) {
    PipelineStats s;
    s.cycles = 14;
    s.retired = 7;
    s.stalls = {3, 0, 0, 0};
    s.jumps = 2, s.wrong = 1;
    EXPECT_EQ(format_pipeline(s), "PIPELINE 週期 14 = 退休 7 + 4 + 資料 3 + 控制 0 + 排空 0 + 多週期 0，CPI 2.000\n"
                                  "PREDICT  跳躍 2：猜錯 1、方向對但目標晚一級 0");
}

TEST(Pipeline, SlotFromStep) {
    Commit c;
    c.pc = 0x80000004;
    c.insn = 0x00100093;
    const PipelineSlot ok = slot_of(0x80000004, StepResult{}, c);
    EXPECT_EQ(ok.insn, 0x00100093u);
    EXPECT_FALSE(ok.trap);
    StepResult t;
    t.trapped = true;
    const PipelineSlot trap = slot_of(0x80000008, t, c);  // commit 是上一條留下的，不能拿來用
    EXPECT_TRUE(trap.trap);
    EXPECT_EQ(trap.pc, 0x80000008u);
    EXPECT_EQ(trap.insn, 0u);
}

}  // namespace
