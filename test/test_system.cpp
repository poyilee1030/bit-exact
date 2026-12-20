// System：載入 ELF、tohost 接在 RAM 中間、跑到有結果或跑滿步數。
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

#include "bitexact/csr.h"
#include "bitexact/elf.h"
#include "bitexact/npu/regs.h"
#include "bitexact/system.h"

using bitexact::ElfError;
using bitexact::ElfImage;
using bitexact::MemResult;
using bitexact::RunResult;
using bitexact::System;

namespace {

ElfImage sample() {
    return bitexact::load_elf_file(std::string(BITEXACT_ASM_DIR) + "/elf_sample.elf");
}

TEST(System, RunsTheSampleToPass) {
    System sys;
    sys.load(sample());
    const RunResult r = sys.run(1000);
    EXPECT_EQ(r.outcome, RunResult::Outcome::Passed);
    EXPECT_EQ(r.tohost_value, 1u);
    EXPECT_EQ(sys.hart().reg(10), 0x12345678u);  // .data 有載入
    EXPECT_EQ(sys.hart().reg(11), 0u);           // .bss 補 0
    EXPECT_FALSE(r.first_trap.has_value());
    EXPECT_EQ(r.steps, 11u);  // la(2) + lw + la(2) + lw + sw + li + la(2) + sw：寫完 tohost 就停
}

TEST(System, RamAroundTohostStillWorks) {
    System sys;
    const ElfImage img = sample();
    sys.load(img);
    const uint32_t t = *img.tohost;
    uint32_t v = 0;
    // tohost 前後的 RAM 照常讀寫；tohost 本身是裝置。
    ASSERT_EQ(sys.bus().write(t - 4, 4, 0xAABBCCDD), MemResult::Ok);
    ASSERT_EQ(sys.bus().read(t - 4, 4, v), MemResult::Ok);
    EXPECT_EQ(v, 0xAABBCCDDu);
    ASSERT_EQ(sys.bus().write(t + 8, 4, 0x11223344), MemResult::Ok);
    ASSERT_EQ(sys.bus().read(t + 8, 4, v), MemResult::Ok);
    EXPECT_EQ(v, 0x11223344u);
    EXPECT_EQ(sys.bus().write(t, 1, 1), MemResult::AccessFault);  // ToHost 只收 32 位元
    // RAM 的頭和尾。
    EXPECT_EQ(sys.bus().read(System::kRamBase, 4, v), MemResult::Ok);
    EXPECT_EQ(sys.bus().read(System::kRamBase + (16u << 20) - 4, 4, v), MemResult::Ok);
    EXPECT_EQ(sys.bus().read(System::kRamBase + (16u << 20), 4, v), MemResult::AccessFault);
}

TEST(System, TimeoutWhenTohostIsNeverWritten) {
    System sys;
    sys.load(sample());
    const RunResult r = sys.run(3);
    EXPECT_EQ(r.outcome, RunResult::Outcome::Timeout);
    EXPECT_EQ(r.steps, 3u);
}

TEST(System, RecordsTheFirstTrap) {
    // 入口改成一個沒有東西的位址：第一步就取指令錯誤；mtvec 還是 0，之後每一步都在 0 錯。
    ElfImage img = sample();
    img.entry = System::kRamBase + (16u << 20);
    System sys;
    sys.load(img);
    const RunResult r = sys.run(5);
    EXPECT_EQ(r.outcome, RunResult::Outcome::Timeout);
    ASSERT_TRUE(r.first_trap.has_value());
    EXPECT_EQ(r.first_trap->cause, bitexact::cause::kInstrAccessFault);
    EXPECT_EQ(r.first_trap_pc, System::kRamBase + (16u << 20));
    // 最後一次：跳到 mtvec = 0 之後，一直在位址 0 取指令錯誤。
    ASSERT_TRUE(r.last_trap.has_value());
    EXPECT_EQ(r.last_trap->cause, bitexact::cause::kInstrAccessFault);
    EXPECT_EQ(r.last_trap_pc, 0u);
}

// 讀回 tmpfile 的全部內容。
std::string slurp(std::FILE* f) {
    std::rewind(f);
    std::string s;
    for (int ch = std::fgetc(f); ch != EOF; ch = std::fgetc(f)) s.push_back(static_cast<char>(ch));
    return s;
}

TEST(System, TraceHasOneLinePerRetiredInstruction) {
    System sys;
    sys.load(sample());
    std::FILE* f = std::tmpfile();
    ASSERT_NE(f, nullptr);
    const RunResult r = sys.run(100, f);
    const std::string t = slurp(f);
    std::fclose(f);
    ASSERT_EQ(r.outcome, RunResult::Outcome::Passed);
    ASSERT_FALSE(r.first_trap.has_value());
    EXPECT_EQ(static_cast<uint64_t>(std::count(t.begin(), t.end(), '\n')), r.steps);
    EXPECT_EQ(t.rfind("core   0: 3 0x80000000 (", 0), 0u);  // 第一行是入口
    // 最後一行是寫 tohost 的那條 sw：值 1、寬度 4。
    EXPECT_NE(t.find(" 0x00000001\n", t.size() - 13), std::string::npos) << t;
}

TEST(System, TraceSkipsInstructionsThatTrap) {
    ElfImage img = sample();
    img.entry = System::kRamBase + (16u << 20);  // 每一步都取指令錯誤
    System sys;
    sys.load(img);
    std::FILE* f = std::tmpfile();
    ASSERT_NE(f, nullptr);
    sys.run(5, f);
    EXPECT_EQ(slurp(f), "");
    std::fclose(f);
}

TEST(System, FailedLoadLeavesRamUntouched) {
    // 被拒絕的映像（沒有 tohost）不能已經把段寫進 RAM：同一台機器之後載入別的程式時會看到殘留。
    ElfImage rejected = sample();
    rejected.tohost.reset();
    rejected.segments[0].addr += 0x8000;  // 放到樣本用不到的地方：0x80008000
    System sys;
    EXPECT_THROW(sys.load(rejected), ElfError);
    sys.load(sample());
    uint32_t v = 0xDEADBEEF;
    ASSERT_EQ(sys.bus().read(System::kRamBase + 0x8000, 4, v), MemResult::Ok);
    EXPECT_EQ(v, 0u);
}

TEST(System, RejectsImagesItCannotPlace) {
    ElfImage no_tohost = sample();
    no_tohost.tohost.reset();
    EXPECT_THROW(System().load(no_tohost), ElfError);

    ElfImage low = sample();
    low.segments[0].addr = 0x7FFFF000u;  // 在 RAM 前面
    EXPECT_THROW(System().load(low), ElfError);

    ElfImage big = sample();
    big.segments[1].memsz = 32u << 20;  // 超出 16 MiB
    EXPECT_THROW(System().load(big), ElfError);

    ElfImage outside = sample();
    outside.tohost = 0x10000000u;  // tohost 不在 RAM 裡
    EXPECT_THROW(System().load(outside), ElfError);
}

// Step 17：NPU 接在 0x1001_0000，核心每走一步 NPU 前進一個週期（規格第 10 節）。
// 程式寫完暫存器、寫 START，store 之後第 58 條指令讀到 BUSY、第 59 條讀到 DONE（這一層 59 週期）。
TEST(System, NpuOnTheBusCountsOneCyclePerStep) {
    System sys;
    const ElfImage img = bitexact::load_elf_file(std::string(BITEXACT_ASM_DIR) + "/npu_relu.elf");
    sys.load(img);
    const RunResult r = sys.run(1000);
    ASSERT_EQ(r.outcome, RunResult::Outcome::Passed);
    EXPECT_FALSE(r.first_trap.has_value());
    EXPECT_EQ(sys.hart().reg(11), NPU_STATUS_BUSY_MASK);  // a1
    EXPECT_EQ(sys.hart().reg(12), NPU_STATUS_DONE_MASK);  // a2
    EXPECT_EQ(sys.hart().reg(13), 59u);                   // a3 = CYCLES
    // 輸出 = max(x, −5)。output 緊接在 input（4 位元組）後面；input 在 layer（8 位元組）後面。
    uint32_t base = 0;
    ASSERT_EQ(sys.bus().read(NPU_BASE_ADDR + NPU_OUT_ADDR_OFFSET, 4, base), MemResult::Ok);
    uint32_t v = 0;
    ASSERT_EQ(sys.bus().read(base, 4, v), MemResult::Ok);
    EXPECT_EQ(v, 0xFB0AFB03u);  // 位元組 3、−5、10、−5（小端序）
}

// Step 18：NPU 完成時拉起中斷線（規格 7.4），核心在下一條指令之前進 trap（特權規格）。
// 第 59 步走完時 DONE 設起，所以 START 之後的第 59 個 addi 被打斷：mepc 指向它、那時 a4 = 58。
TEST(System, NpuInterruptIsTakenBeforeTheNextInstruction) {
    System sys;
    const ElfImage img = bitexact::load_elf_file(std::string(BITEXACT_ASM_DIR) + "/npu_irq.elf");
    sys.load(img);
    const RunResult r = sys.run(1000);
    ASSERT_EQ(r.outcome, RunResult::Outcome::Passed);
    ASSERT_TRUE(r.first_trap.has_value());
    EXPECT_EQ(r.first_trap->cause, 0x8000000Bu);
    EXPECT_EQ(r.last_trap->cause, 0x8000000Bu) << "只進一次 trap：處理程式清了 DONE";
    const uint32_t start_store = sys.hart().reg(10);  // a0
    EXPECT_EQ(sys.hart().reg(15), start_store + 4 * 59) << "mepc = 第 59 個 addi";
    EXPECT_EQ(sys.hart().reg(16), 0x8000000Bu);       // a6 = mcause
    EXPECT_EQ(sys.hart().reg(17), 58u) << "進 trap 時做完了 58 個 addi";
    EXPECT_EQ(sys.hart().reg(14), 100u) << "mret 回去把剩下的做完";
    EXPECT_EQ(sys.hart().reg(13), 59u);  // CYCLES
    EXPECT_FALSE(sys.npu().irq());
}

}  // namespace

