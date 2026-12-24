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
    bool multi = false;  // 有乘除法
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
                else
                    c.multi = true;
            }
            out.push_back(c);
        } else if (word == "total") {
            // total 8 = 4 + 4 + data 0 + control 0 + drain 0 + multi 0
            PipelineStats& s = out.back().total;
            std::string t;
            in >> s.cycles >> t >> s.retired >> t >> t >> t >> t >> s.stalls[0] >> t >> t >> s.stalls[1] >> t >> t >> s.stalls[2];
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
Result walk(const std::vector<PipelineSlot>& slots) {
    Result r;
    PipelineModel p([&](const PipelineModel::Record& x) { r.rows.push_back(x); });
    for (const PipelineSlot& s : slots) p.push(s);
    p.finish();
    r.stats = p.stats();
    return r;
}
// 從 0x80000000 起一條接一條
Result walk_words(const std::vector<uint32_t>& words) {
    std::vector<PipelineSlot> slots;
    for (uint32_t w : words) slots.push_back({0x80000000u + 4 * static_cast<uint32_t>(slots.size()), w, false});
    return walk(slots);
}

TEST(Pipeline, HandDrawnCasesWithoutForwarding) {
    int used = 0;
    for (const Case& c : load_cases()) {
        if (c.forwarding == "on" || c.multi) continue;  // Step 33
        SCOPED_TRACE(c.name);
        ++used;
        std::vector<PipelineSlot> slots;
        for (const auto& r : c.rows) slots.push_back(r.slot);
        const Result got = walk(slots);
        ASSERT_EQ(got.rows.size(), c.rows.size());
        for (size_t i = 0; i < c.rows.size(); ++i) {
            EXPECT_EQ(got.rows[i].slot.pc, c.rows[i].slot.pc);
            EXPECT_EQ(got.rows[i].at, c.rows[i].at) << "第 " << i + 1 << " 條";
        }
        EXPECT_EQ(got.stats.cycles, c.total.cycles);
        EXPECT_EQ(got.stats.retired, c.total.retired);
        EXPECT_EQ(got.stats.stalls, c.total.stalls);
    }
    EXPECT_EQ(used, 8);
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
    s.stalls = {3, 0, 0};
    EXPECT_EQ(format_pipeline(s), "PIPELINE 週期 14 = 退休 7 + 4 + 資料 3 + 控制 0 + 排空 0，CPI 2.000");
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
