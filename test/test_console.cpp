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
    EXPECT_EQ(c.size(), 0x1000u);  // 和 Spike 一樣佔一整頁（4 KiB），8 個暫存器在頁裡重複出現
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

uint32_t rd(Console& c, uint32_t off) {
    uint32_t v = 0x55AA;
    EXPECT_EQ(c.read(off, 1, v), MemResult::Ok) << off;
    return v;
}

TEST(Console, ResetValuesMatchSpike) {
    // Spike 的 ns16550_t 建構子：IER 0、IIR「沒有中斷」、LCR 0、MCR = OUT2、MSR = DCD|DSR|CTS、SCR 0。
    Console c(nullptr);
    EXPECT_EQ(rd(c, 0), 0x00u);  // RBR：沒有輸入
    EXPECT_EQ(rd(c, 1), 0x00u);  // IER
    EXPECT_EQ(rd(c, 2), 0xC1u);  // IIR：FIFO 位元（0xC0）| 沒有中斷（0x01）
    EXPECT_EQ(rd(c, 3), 0x00u);  // LCR
    EXPECT_EQ(rd(c, 4), 0x08u);  // MCR：OUT2
    EXPECT_EQ(rd(c, 5), 0x60u);  // LSR
    EXPECT_EQ(rd(c, 6), 0xB0u);  // MSR
    EXPECT_EQ(rd(c, 7), 0x00u);  // SCR
}

TEST(Console, SettingRegistersReadBackAndPrintNothing) {
    std::FILE* f = std::tmpfile();
    ASSERT_NE(f, nullptr);
    Console c(f);
    EXPECT_EQ(c.write(7, 1, 0x5A), MemResult::Ok);  // SCR：韌體常用來探測「有沒有 UART」
    EXPECT_EQ(c.write(1, 1, 0xFD), MemResult::Ok);  // IER：只留低 4 位元
    EXPECT_EQ(c.write(3, 1, 0x03), MemResult::Ok);  // LCR：8N1
    EXPECT_EQ(c.write(4, 1, 0x0B), MemResult::Ok);  // MCR：DTR|RTS|OUT2
    EXPECT_EQ(c.write(2, 1, 0xC7), MemResult::Ok);  // FCR（只能寫；同一個位址讀到的是 IIR）
    EXPECT_EQ(c.write(5, 1, 0x00), MemResult::Ok);  // LSR：寫了不理
    EXPECT_EQ(c.write(6, 1, 0x00), MemResult::Ok);  // MSR：寫了不理
    EXPECT_EQ(rd(c, 7), 0x5Au);
    EXPECT_EQ(rd(c, 1), 0x0Du);
    EXPECT_EQ(rd(c, 3), 0x03u);
    EXPECT_EQ(rd(c, 4), 0x0Bu);
    EXPECT_EQ(rd(c, 5), 0x60u);
    EXPECT_EQ(rd(c, 6), 0xB0u);
    EXPECT_EQ(slurp(f), "");
    std::fclose(f);
}

TEST(Console, DivisorLatchTakesOffsetsZeroAndOne) {
    // 標準的鮑率設定：LCR.DLAB = 1，偏移 0／1 變成除數 DLL／DLM，寫了不印字。
    std::FILE* f = std::tmpfile();
    ASSERT_NE(f, nullptr);
    Console c(f);
    EXPECT_EQ(c.write(3, 1, 0x80), MemResult::Ok);
    EXPECT_EQ(rd(c, 0), 0x0Cu);  // Spike 的 DLL 初值
    EXPECT_EQ(c.write(0, 1, 0x01), MemResult::Ok);
    EXPECT_EQ(c.write(1, 1, 0x02), MemResult::Ok);
    EXPECT_EQ(rd(c, 0), 0x01u);
    EXPECT_EQ(rd(c, 1), 0x02u);
    EXPECT_EQ(c.write(3, 1, 0x03), MemResult::Ok);  // DLAB = 0：回到 RBR／THR、IER
    EXPECT_EQ(rd(c, 1), 0x00u);
    EXPECT_EQ(c.write(0, 1, 'x'), MemResult::Ok);
    EXPECT_EQ(slurp(f), "x");
    std::fclose(f);
}

TEST(Console, InterruptIdFollowsTheEnableBits) {
    // 沒有中斷線（模型沒有中斷控制器），但 IIR 的讀值照 Spike 算：
    // 開了 THRI，傳送端永遠是空的 → 0xC2；回到 0 → 0xC1。
    Console c(nullptr);
    EXPECT_EQ(c.write(1, 1, 0x02), MemResult::Ok);
    EXPECT_EQ(rd(c, 2), 0xC2u);
    EXPECT_EQ(c.write(1, 1, 0x00), MemResult::Ok);
    EXPECT_EQ(rd(c, 2), 0xC1u);
}

TEST(Console, LoopbackSendsBytesBackToTheReceiver) {
    // MCR.LOOP：寫 THR 的位元組不印出來，進接收佇列；LSR.DR = 1，讀 RBR 取回。
    std::FILE* f = std::tmpfile();
    ASSERT_NE(f, nullptr);
    Console c(f);
    EXPECT_EQ(c.write(4, 1, 0x18), MemResult::Ok);
    EXPECT_EQ(c.write(1, 1, 0x01), MemResult::Ok);  // IER.RDI
    EXPECT_EQ(c.write(0, 1, 'A'), MemResult::Ok);
    EXPECT_EQ(c.write(0, 1, 'B'), MemResult::Ok);
    EXPECT_EQ(rd(c, 5), 0x61u);
    EXPECT_EQ(rd(c, 2), 0xC4u);  // 收到資料的中斷
    EXPECT_EQ(rd(c, 0), static_cast<uint32_t>('A'));
    EXPECT_EQ(rd(c, 0), static_cast<uint32_t>('B'));
    EXPECT_EQ(rd(c, 5), 0x60u);
    EXPECT_EQ(rd(c, 2), 0xC1u);
    EXPECT_EQ(c.write(2, 1, 0x00), MemResult::Ok);
    for (int i = 0; i < 70; ++i) EXPECT_EQ(c.write(0, 1, 'z'), MemResult::Ok);  // 佇列 64 個就滿
    int n = 0;
    while (rd(c, 5) & 1u) {
        EXPECT_EQ(rd(c, 0), static_cast<uint32_t>('z'));
        ++n;
    }
    EXPECT_EQ(n, 64);
    EXPECT_EQ(c.write(4, 1, 0x1A), MemResult::Ok);
    EXPECT_EQ(c.write(0, 1, 'q'), MemResult::Ok);
    EXPECT_EQ(c.write(2, 1, 0x02), MemResult::Ok);  // FCR：清空接收佇列
    EXPECT_EQ(rd(c, 5), 0x60u);
    EXPECT_EQ(slurp(f), "");
    std::fclose(f);
}

TEST(Console, RegistersRepeatAcrossThePage) {
    // Spike 只看位址的低 3 位元：0x10000008 是 THR、0x1000000D 是 LSR。
    std::FILE* f = std::tmpfile();
    ASSERT_NE(f, nullptr);
    Console c(f);
    EXPECT_EQ(c.write(8, 1, 'p'), MemResult::Ok);
    EXPECT_EQ(c.write(0xFF8, 1, 'q'), MemResult::Ok);
    EXPECT_EQ(rd(c, 13), 0x60u);
    EXPECT_EQ(rd(c, 0xFFA), 0xC1u);
    EXPECT_EQ(slurp(f), "pq");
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
