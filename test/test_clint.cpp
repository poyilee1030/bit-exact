// CLINT（Step 35）：mtime、mtimecmp、msip，和 System 把它接到核心的那一段。
#include <gtest/gtest.h>

#include "bitexact/clint.h"
#include "bitexact/elf.h"
#include "bitexact/system.h"

using namespace bitexact;

namespace {

uint32_t rd(Clint& c, uint32_t off) {
    uint32_t v = 0xDEAD;
    EXPECT_EQ(c.read(off, 4, v), MemResult::Ok) << std::hex << off;
    return v;
}
void wr(Clint& c, uint32_t off, uint32_t v) { EXPECT_EQ(c.write(off, 4, v), MemResult::Ok) << std::hex << off; }

TEST(Clint, TimerFiresWhenTimeReachesCompare) {
    Clint c;
    EXPECT_TRUE(c.timer_irq()) << "兩個都從 0 開始：開機就待決（和 Spike 相同）";
    wr(c, Clint::kMtimecmp, 3);
    for (uint32_t t = 0; t < 3; ++t) {
        EXPECT_EQ(rd(c, Clint::kMtime), t);
        EXPECT_FALSE(c.timer_irq());
        c.tick();
    }
    EXPECT_TRUE(c.timer_irq()) << "mtime = 3 = mtimecmp 的那一步";
    c.tick();
    EXPECT_TRUE(c.timer_irq()) << "沒有人管就一直在";
    wr(c, Clint::kMtimecmp, 10);
    EXPECT_FALSE(c.timer_irq()) << "設到未來就放開";
}

TEST(Clint, SixtyFourBitsInTwoHalves) {
    Clint c;
    wr(c, Clint::kMtime, 0xFFFFFFFF);
    wr(c, Clint::kMtime + 4, 7);
    c.tick();
    EXPECT_EQ(rd(c, Clint::kMtime), 0u) << "進位到高半";
    EXPECT_EQ(rd(c, Clint::kMtime + 4), 8u);
    wr(c, Clint::kMtimecmp + 4, 8);
    wr(c, Clint::kMtimecmp, 1);
    EXPECT_EQ(rd(c, Clint::kMtimecmp + 4), 8u);
    EXPECT_FALSE(c.timer_irq());
    c.tick();
    EXPECT_TRUE(c.timer_irq());
}

// 規格建議的順序：先把低半寫成最大，再寫高半，最後寫低半。中間不會有「比現在小」的值。
TEST(Clint, WritingCompareInTheWrongOrderFiresOnce) {
    Clint c;
    wr(c, Clint::kMtime, 0xFFFFFF00);
    wr(c, Clint::kMtimecmp, 0xFFFFFFF0);  // 舊的：0x0_FFFFFFF0
    ASSERT_FALSE(c.timer_irq());
    // 要改成 0x1_00000010。先寫低半：變成 0x0_00000010，早就過了
    wr(c, Clint::kMtimecmp, 0x10);
    EXPECT_TRUE(c.timer_irq()) << "假的中斷";
    wr(c, Clint::kMtimecmp + 4, 1);
    EXPECT_FALSE(c.timer_irq());
}

TEST(Clint, SoftwareInterruptIsOneBit) {
    Clint c;
    wr(c, Clint::kMsip, 0xFFFFFFFF);
    EXPECT_TRUE(c.software_irq());
    EXPECT_EQ(rd(c, Clint::kMsip), 1u);
    wr(c, Clint::kMsip, 2);
    EXPECT_FALSE(c.software_irq());
}

TEST(Clint, OnlyWordsAtKnownOffsets) {
    Clint c;
    uint32_t v = 0;
    EXPECT_EQ(c.read(Clint::kMtime, 1, v), MemResult::AccessFault);
    EXPECT_EQ(c.write(Clint::kMsip, 2, 1), MemResult::AccessFault);
    for (uint32_t off : {0x4u, 0x3FFCu, 0x4008u, 0xBFF4u, 0x8000u}) {
        EXPECT_EQ(c.read(off, 4, v), MemResult::AccessFault) << std::hex << off;
        EXPECT_EQ(c.write(off, 4, 1), MemResult::AccessFault) << std::hex << off;
    }
    EXPECT_FALSE(c.software_irq());
}

// 整台機器：從組語寫的程式跑起。
RunResult run_asm(const char* name, uint64_t max_steps, System& sys) {
    sys.load(load_elf_file(std::string(BITEXACT_ASM_DIR "/") + name + ".elf"));
    return sys.run(max_steps);
}

TEST(ClintSystem, WakesUpNoMatterWhereTheInterruptLands) {
    System sys;
    const RunResult r = run_asm("wfi_race", 100000, sys);
    EXPECT_EQ(r.outcome, RunResult::Outcome::Passed) << "停在 wfi：" << r.ended_waiting;
    EXPECT_EQ(r.interrupts, 40u);  // 40 個位置各一次
    EXPECT_GT(r.waiting, 0u) << "有些位置真的睡了";
}

// 同一支程式，查旗標時沒有關中斷：至少有一個位置會睡死。沒有這個測試，上面那個可能只是沒碰到。
TEST(ClintSystem, CheckingWithInterruptsOnSleepsForever) {
    System sys;
    const RunResult r = run_asm("wfi_race_bad", 100000, sys);
    EXPECT_EQ(r.outcome, RunResult::Outcome::Timeout);
    EXPECT_TRUE(r.ended_waiting);
}

TEST(ClintSystem, TimeCsrFollowsTheDevice) {
    System sys;
    sys.clint().write(Clint::kMtime, 4, 0xFFFFFFFF);
    sys.clint().write(Clint::kMtime + 4, 4, 2);
    run_asm("wfi_race", 1, sys);  // 走一步
    uint32_t lo = 9, hi = 9;
    EXPECT_TRUE(sys.hart().csrs().read(csr::kTime, lo));
    EXPECT_TRUE(sys.hart().csrs().read(csr::kTimeh, hi));
    EXPECT_EQ(lo, 0u);
    EXPECT_EQ(hi, 3u);
    EXPECT_FALSE(sys.hart().csrs().write(csr::kTime, 0)) << "唯讀";
}

}  // namespace
