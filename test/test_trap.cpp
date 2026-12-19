// trap 的進出：Hart 遇到例外時存下什麼、跳到哪裡；MRET 怎麼回去。
//
// 依據：特權規格「Machine-Mode Traps」（mepc、mcause、mtval、mstatus 的 MIE／MPIE／MPP）與 MRET 的說明。
#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "bitexact/csr.h"
#include "bitexact/hart.h"
#include "bitexact/ram.h"
#include "bitexact/tohost.h"
#include "bitexact/trap.h"
#include "encode.h"
#include "fake_bus.h"

using bitexact::Hart;
using bitexact::StepResult;
namespace csr = bitexact::csr;
namespace cause = bitexact::cause;
namespace mstatus = bitexact::mstatus;

namespace {

constexpr uint32_t kCode = 0x80000000u;
constexpr uint32_t kHandler = 0x80000100u;
constexpr uint32_t kData = 0x00001000u;
constexpr uint32_t t0 = 5, t1 = 6;

class TrapTest : public ::testing::Test {
  protected:
    TrapTest() {
        hart.csrs().write(csr::kMtvec, kHandler);
        hart.csrs().write(csr::kMstatus, mstatus::kMie);  // 進 trap 前中斷是開的
    }
    StepResult exec(uint32_t insn) {
        bus.poke32(hart.pc(), insn);
        return hart.step();
    }
    uint32_t get(uint16_t a) {
        uint32_t v = 0;
        EXPECT_TRUE(hart.csrs().read(a, v));
        return v;
    }

    FakeBus bus;
    Hart hart{bus};
};

TEST_F(TrapTest, IllegalInstructionEntersTheHandler) {
    hart.set_pc(kCode + 0x20);
    const StepResult r = exec(0xFFFFFFFF);
    EXPECT_TRUE(r.trapped);
    EXPECT_EQ(hart.pc(), kHandler);
    EXPECT_EQ(get(csr::kMepc), kCode + 0x20);  // 指向出事的那條指令，不是下一條
    EXPECT_EQ(get(csr::kMcause), cause::kIllegalInstr);
    EXPECT_EQ(get(csr::kMtval), 0xFFFFFFFFu);  // 非法的指令字本身
    // MPIE ← MIE（1）、MIE ← 0、MPP = M。
    EXPECT_EQ(get(csr::kMstatus), mstatus::kMpie | mstatus::kMpp);
}

TEST_F(TrapTest, EcallThenMretReturnsPastTheEcall) {
    hart.set_pc(kCode + 0x40);
    exec(enc::ecall());
    EXPECT_EQ(hart.pc(), kHandler);
    EXPECT_EQ(get(csr::kMcause), cause::kEcallFromM);
    EXPECT_EQ(get(csr::kMtval), 0u);
    EXPECT_EQ(get(csr::kMepc), kCode + 0x40);
    // 處理程式：mepc += 4（ecall 是「呼叫」，回去要跳過它），再 mret。
    exec(enc::csrrs(t0, csr::kMepc, 0));
    exec(enc::addi(t0, t0, 4));
    exec(enc::csrrw(0, csr::kMepc, t0));
    const StepResult r = exec(enc::mret());
    EXPECT_FALSE(r.trapped);
    EXPECT_EQ(hart.pc(), kCode + 0x44);
    // MIE ← MPIE（1）、MPIE ← 1、MPP 仍是 M。
    EXPECT_EQ(get(csr::kMstatus), mstatus::kMie | mstatus::kMpie | mstatus::kMpp);
}

TEST_F(TrapTest, MretWithMpieClearedLeavesInterruptsOff) {
    hart.csrs().write(csr::kMstatus, 0);  // riscv-tests 開頭的 csrwi mstatus, 0
    hart.csrs().write(csr::kMepc, kCode + 0x80);
    exec(enc::mret());
    EXPECT_EQ(hart.pc(), kCode + 0x80);
    EXPECT_EQ(get(csr::kMstatus), mstatus::kMpie | mstatus::kMpp);  // 0x1880
}

TEST_F(TrapTest, MisalignedLoadReportsTheAddress) {
    hart.set_reg(t0, kData);
    hart.set_reg(t1, 0x55);
    exec(enc::lw(t1, t0, 2));
    EXPECT_EQ(hart.pc(), kHandler);
    EXPECT_EQ(get(csr::kMcause), cause::kLoadAddrMisaligned);
    EXPECT_EQ(get(csr::kMtval), kData + 2);
    EXPECT_EQ(hart.reg(t1), 0x55u);
}

TEST_F(TrapTest, EbreakReportsItsPc) {
    hart.set_pc(kCode + 0x60);
    exec(enc::ebreak());
    EXPECT_EQ(get(csr::kMcause), cause::kBreakpoint);
    EXPECT_EQ(get(csr::kMtval), kCode + 0x60);
}

TEST_F(TrapTest, TrappedInstructionDoesNotRetire) {
    exec(enc::ecall());
    EXPECT_EQ(get(csr::kMinstret), 0u);
    exec(enc::addi(t0, t0, 1));  // 處理程式的第一條指令
    EXPECT_EQ(get(csr::kMinstret), 1u);
}

TEST_F(TrapTest, FetchFaultJumpsToTheHandler) {
    bus.faults.insert(kCode + 0x200);
    hart.set_pc(kCode + 0x200);
    const StepResult r = hart.step();
    EXPECT_TRUE(r.trapped);
    EXPECT_EQ(hart.pc(), kHandler);
    EXPECT_EQ(get(csr::kMcause), cause::kInstrAccessFault);
    EXPECT_EQ(get(csr::kMtval), kCode + 0x200);
}

// ---------- 驗收：組譯出來的 trap 程式 ----------

TEST(TrapProgram, HandlerReportsMcauseThroughTohost) {
    std::ifstream f(std::string(BITEXACT_ASM_DIR) + "/trap_mcause.bin", std::ios::binary);
    const std::vector<uint8_t> image{std::istreambuf_iterator<char>(f),
                                     std::istreambuf_iterator<char>()};
    ASSERT_GE(image.size(), 16u);

    // RAM 0x80000000–0x80000FFF、tohost 0x80001000（和程式裡寫的位址一樣）。
    bitexact::Ram ram(0x1000);
    ram.load(0, image);
    bitexact::ToHost tohost;
    bitexact::SystemBus bus;
    bus.map(kCode, ram);
    bus.map(0x80001000, tohost);
    Hart hart(bus);

    int steps = 0;
    int traps = 0;
    while (!tohost.done() && steps < 100) {
        if (hart.step().trapped) ++traps;
        ++steps;
    }
    ASSERT_TRUE(tohost.done()) << "100 步內沒有寫 tohost";
    EXPECT_EQ(tohost.state(), bitexact::ToHost::State::Failed);
    EXPECT_EQ(tohost.test_number(), cause::kIllegalInstr);
    EXPECT_EQ(traps, 1);
    // la（2 條）＋ csrw 之後就是那個全 0 的字：mepc 指向它。
    uint32_t mepc = 0;
    ASSERT_TRUE(hart.csrs().read(csr::kMepc, mepc));
    EXPECT_EQ(mepc, kCode + 12);
    uint32_t word = 1;
    ASSERT_EQ(ram.read(mepc - kCode, 4, word), bitexact::MemResult::Ok);
    EXPECT_EQ(word, 0u);
}

}  // namespace
