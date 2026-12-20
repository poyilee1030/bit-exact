// 解碼快取（Step 10）：同一個指令字只解碼一次。
//
// 快取只是加速，不能改變任何結果：開與關，逐指令紀錄一個位元組都不能差；
// 程式改寫自己之後，執行的一定是新的指令。
#include <gtest/gtest.h>

#include <cstdio>
#include <string>

#include "bitexact/elf.h"
#include "bitexact/system.h"

namespace {

std::string asm_elf(const char* name) { return std::string(BITEXACT_ASM_DIR) + "/" + name; }

struct Traced {
    bitexact::RunResult result;
    std::string trace;
    uint32_t a0 = 0;
    uint64_t hits = 0;
    uint64_t misses = 0;
};

Traced run_traced(const std::string& elf, bool cache) {
    bitexact::System sys;
    sys.hart().set_decode_cache(cache);
    sys.load(bitexact::load_elf_file(elf));
    std::FILE* f = std::tmpfile();
    EXPECT_NE(f, nullptr);
    Traced t;
    t.result = sys.run(100000, f);
    std::rewind(f);
    for (int ch = std::fgetc(f); ch != EOF; ch = std::fgetc(f)) t.trace.push_back(static_cast<char>(ch));
    std::fclose(f);
    t.a0 = sys.hart().reg(10);
    t.hits = sys.hart().decode_cache_hits();
    t.misses = sys.hart().decode_cache_misses();
    return t;
}

TEST(DecodeCache, SelfModifyingCodeRunsTheNewInstruction) {
    // selfmod.S：第一次執行 a0 += 1，改寫成 a0 += 100 之後再執行一次 → 101
    const Traced t = run_traced(asm_elf("selfmod.elf"), true);
    EXPECT_EQ(t.result.outcome, bitexact::RunResult::Outcome::Passed);
    EXPECT_EQ(t.a0, 101u);
}

TEST(DecodeCache, OnAndOffGiveTheSameTrace) {
    for (const char* name : {"selfmod.elf", "muldiv_sweep.elf", "console_regs.elf"}) {
        const Traced off = run_traced(asm_elf(name), false);
        const Traced on = run_traced(asm_elf(name), true);
        EXPECT_EQ(on.result.outcome, off.result.outcome) << name;
        EXPECT_EQ(on.result.steps, off.result.steps) << name;
        EXPECT_FALSE(off.trace.empty()) << name;
        EXPECT_EQ(on.trace, off.trace) << name;
    }
}

TEST(DecodeCache, SecondPassThroughALoopHits) {
    // selfmod.S 的迴圈跑兩次：第二次經過的指令都已經解碼過（改寫過的那一條除外）。
    const Traced on = run_traced(asm_elf("selfmod.elf"), true);
    EXPECT_EQ(on.hits + on.misses, on.result.steps);  // 每一次取到指令都查一次快取
    EXPECT_GE(on.hits, 4u);  // lw、sw、fence.i、addi、bnez 的第二次，至少 4 條
    const Traced off = run_traced(asm_elf("selfmod.elf"), false);
    EXPECT_EQ(off.hits, 0u);
    EXPECT_EQ(off.misses, 0u);
}

TEST(DecodeCache, TurningItOffOrOnResetsTheCounters) {
    // set_decode_cache 之後的計數只屬於之後的執行：關掉之後不能還留著開著時的命中次數。
    bitexact::System sys;
    sys.load(bitexact::load_elf_file(asm_elf("selfmod.elf")));
    sys.run(100000);
    ASSERT_GT(sys.hart().decode_cache_hits(), 0u);
    sys.hart().set_decode_cache(false);
    EXPECT_EQ(sys.hart().decode_cache_hits(), 0u);
    EXPECT_EQ(sys.hart().decode_cache_misses(), 0u);
}

}  // namespace
