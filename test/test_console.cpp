// Console：寫一個位元組就輸出一個字元。
//
// 暫存器的配置照 Spike 的 ns16550 UART（riscv/ns16550.cc，reg-shift 0、reg-io-width 1），
// 讓同一個韌體在本模型和 Spike 上印出一樣的東西、存取一樣的位址。
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <string>

#include "bitexact/console.h"
#include "bitexact/elf.h"
#include "bitexact/system.h"

using bitexact::Console;
using bitexact::MemResult;

namespace {

std::string slurp(std::FILE* f) {
    std::fflush(f);
    std::rewind(f);
    std::string s;
    for (int ch = std::fgetc(f); ch != EOF; ch = std::fgetc(f)) s.push_back(static_cast<char>(ch));
    return s;
}

TEST(Console, WritingTheTransmitRegisterPrintsTheByte) {
    std::FILE* f = std::tmpfile();
    ASSERT_NE(f, nullptr);
    Console c(f);
    EXPECT_EQ(c.size(), 8u);  // ns16550 的 8 個暫存器
    EXPECT_EQ(c.write(0, 1, 'O'), MemResult::Ok);
    EXPECT_EQ(c.write(0, 1, 'K'), MemResult::Ok);
    EXPECT_EQ(c.write(0, 1, 0x10A), MemResult::Ok);  // 只取低 8 位元：'\n'
    EXPECT_EQ(slurp(f), "OK\n");
    std::fclose(f);
}

TEST(Console, LineStatusSaysTheTransmitterIsEmpty) {
    // LSR（偏移 5）：THRE（bit 5）、TEMT（bit 6）= 1，韌體輪詢「可以送了嗎」時永遠是可以。
    Console c(nullptr);
    uint32_t v = 0;
    ASSERT_EQ(c.read(5, 1, v), MemResult::Ok);
    EXPECT_EQ(v, 0x60u);
}

TEST(Console, OtherRegistersReadZeroAndIgnoreWrites) {
    std::FILE* f = std::tmpfile();
    ASSERT_NE(f, nullptr);
    Console c(f);
    for (uint32_t off : {1u, 2u, 3u, 4u, 6u, 7u}) {
        EXPECT_EQ(c.write(off, 1, 0xFF), MemResult::Ok) << off;
        uint32_t v = 0x55;
        ASSERT_EQ(c.read(off, 1, v), MemResult::Ok) << off;
        EXPECT_EQ(v, 0u) << off;
    }
    uint32_t v = 0x55;
    ASSERT_EQ(c.read(0, 1, v), MemResult::Ok);  // RBR：沒有輸入，讀到 0
    EXPECT_EQ(v, 0u);
    EXPECT_EQ(slurp(f), "");  // 寫其他暫存器不會印東西
    std::fclose(f);
}

TEST(Console, OnlyByteAccessesAreAllowed) {
    // Spike 的 UART reg-io-width = 1：sh、sw、lh、lw 都是存取錯誤。
    Console c(nullptr);
    uint32_t v = 0;
    EXPECT_EQ(c.write(0, 2, 'A'), MemResult::AccessFault);
    EXPECT_EQ(c.write(0, 4, 'A'), MemResult::AccessFault);
    EXPECT_EQ(c.read(4, 4, v), MemResult::AccessFault);
    EXPECT_EQ(c.read(4, 2, v), MemResult::AccessFault);
}

TEST(Console, SystemMapsItWhereSpikeHasItsUart) {
    std::FILE* f = std::tmpfile();
    ASSERT_NE(f, nullptr);
    bitexact::System sys(16u << 20, f);
    EXPECT_EQ(bitexact::System::kConsoleBase, 0x10000000u);
    sys.load(bitexact::load_elf_file(std::string(BITEXACT_ASM_DIR) + "/console_hello.elf"));
    const bitexact::RunResult r = sys.run(100);
    EXPECT_EQ(r.outcome, bitexact::RunResult::Outcome::Passed);
    EXPECT_EQ(sys.hart().reg(10), 0x60u);  // 程式讀到的 LSR
    EXPECT_EQ(slurp(f), "Hi\n");
    std::fclose(f);
}

}  // namespace
