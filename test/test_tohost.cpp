// tohost 裝置：riscv-tests 的回報協定（env/p/riscv_test.h）。
#include <gtest/gtest.h>

#include <cstdint>

#include "bitexact/bus.h"
#include "bitexact/tohost.h"

using bitexact::MemResult;
using bitexact::ToHost;

namespace {

TEST(ToHost, StartsRunning) {
    ToHost t;
    EXPECT_EQ(t.state(), ToHost::State::Running);
    EXPECT_FALSE(t.done());
    EXPECT_EQ(t.size(), 8u);
}

TEST(ToHost, OneMeansPass) {
    ToHost t;
    ASSERT_EQ(t.write(0, 4, 1), MemResult::Ok);
    EXPECT_EQ(t.state(), ToHost::State::Passed);
    EXPECT_TRUE(t.done());
    EXPECT_EQ(t.test_number(), 0u);
}

TEST(ToHost, OddValueAboveOneIsFailureNumber) {
    ToHost t;
    t.write(0, 4, (3u << 1) | 1);  // RVTEST_FAIL：TESTNUM = 3
    EXPECT_EQ(t.state(), ToHost::State::Failed);
    EXPECT_EQ(t.test_number(), 3u);
    EXPECT_EQ(t.value(), 7u);
}

TEST(ToHost, ZeroAndTheHighWordDoNothing) {
    ToHost t;
    t.write(0, 4, 0);
    t.write(4, 4, 0);  // riscv-tests 寫完低 32 位元再把高 32 位元寫 0
    t.write(4, 4, 1);
    EXPECT_EQ(t.state(), ToHost::State::Running);
}

TEST(ToHost, EvenNonZeroIsAnUnsupportedSyscall) {
    ToHost t;
    t.write(0, 4, 0x80001000);  // Spike 會當成系統呼叫的參數區塊指標
    EXPECT_EQ(t.state(), ToHost::State::Unsupported);
    EXPECT_TRUE(t.done());
}

TEST(ToHost, FirstResultSticks) {
    // riscv-tests 寫完 tohost 之後在迴圈裡一直重寫（j write_tohost）；結果以第一次為準。
    ToHost t;
    t.write(0, 4, 1);
    t.write(0, 4, (5u << 1) | 1);
    EXPECT_EQ(t.state(), ToHost::State::Passed);
    EXPECT_EQ(t.value(), 1u);
}

TEST(ToHost, ReadsBackWhatWasWritten) {
    ToHost t;
    t.write(0, 4, 0);
    t.write(4, 4, 0xABCD);
    uint32_t v = 1;
    ASSERT_EQ(t.read(0, 4, v), MemResult::Ok);
    EXPECT_EQ(v, 0u);
    ASSERT_EQ(t.read(4, 4, v), MemResult::Ok);
    EXPECT_EQ(v, 0xABCDu);
}

TEST(ToHost, PartialAccessIsAnAccessFault) {
    // 協定只用 32 位元的對齊存取（sw）；其他大小當成程式錯誤，回報存取錯誤而不是猜意思。
    ToHost t;
    uint32_t v = 0;
    EXPECT_EQ(t.write(0, 1, 1), MemResult::AccessFault);
    EXPECT_EQ(t.read(2, 2, v), MemResult::AccessFault);
    EXPECT_EQ(t.state(), ToHost::State::Running);
}

TEST(ToHost, WorksBehindTheSystemBus) {
    ToHost t;
    bitexact::SystemBus bus;
    bus.map(0x80001000, t);
    ASSERT_EQ(bus.write(0x80001000, 4, (2u << 1) | 1), MemResult::Ok);
    EXPECT_EQ(t.state(), ToHost::State::Failed);
    EXPECT_EQ(t.test_number(), 2u);
}

}  // namespace
