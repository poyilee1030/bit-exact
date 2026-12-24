// 機器模式外部中斷（Step 18）：特權規格的 mip.MEIP、mie.MEIE、mstatus.MIE。
//
// 三個條件都成立時，在下一條指令執行之前進 trap：mcause 的最高位元是 1（中斷）、編號 11（機器模式外部中斷），
// mepc 是還沒執行的那條指令。MEIP 是位準訊號，由外面的裝置（NPU）拉住，軟體寫 mip 改不了它。
#include <gtest/gtest.h>

#include <cstdint>

#include "bitexact/csr.h"
#include "bitexact/hart.h"
#include "bitexact/trap.h"
#include "encode.h"
#include "fake_bus.h"

using bitexact::Hart;
using bitexact::StepResult;
using namespace enc;
namespace csr = bitexact::csr;
namespace mstatus = bitexact::mstatus;

namespace {

constexpr uint32_t kCode = 0x80000000u;
constexpr uint32_t kHandler = 0x80000100u;
constexpr uint32_t kMeie = 1u << 11;
constexpr uint32_t kMeip = 1u << 11;
constexpr uint32_t kExternal = 0x8000000Bu;  // 中斷位元 | 11
constexpr uint32_t t0 = 5;

class InterruptTest : public ::testing::Test {
  protected:
    InterruptTest() { hart.csrs().write(csr::kMtvec, kHandler); }
    StepResult exec(uint32_t insn) {
        bus.poke32(hart.pc(), insn);
        return hart.step();
    }
    uint32_t get(uint16_t a) {
        uint32_t v = 0;
        EXPECT_TRUE(hart.csrs().read(a, v));
        return v;
    }
    void enable(bool mie, bool meie) {
        hart.csrs().write(csr::kMstatus, mie ? mstatus::kMie : 0);
        hart.csrs().write(csr::kMie, meie ? kMeie : 0);
    }

    FakeBus bus;
    Hart hart{bus};
};

TEST_F(InterruptTest, MeipShowsInMipAndSoftwareCannotChangeIt) {
    EXPECT_EQ(get(csr::kMip), 0u);
    hart.set_external_interrupt(true);
    EXPECT_EQ(get(csr::kMip), kMeip);
    EXPECT_FALSE(exec(csrrw(t0, csr::kMip, 0)).trapped);  // mip 可以寫（WARL），但 MEIP 是裝置拉的
    EXPECT_EQ(hart.reg(t0), kMeip);
    EXPECT_EQ(get(csr::kMip), kMeip);
    hart.set_external_interrupt(false);
    EXPECT_EQ(get(csr::kMip), 0u);
}

TEST_F(InterruptTest, WritingMipIsLoggedLikeSpike) {
    // Spike 的逐指令紀錄印出對 mip 的寫入（寫完讀回的值），所以這裡也要印，比對時才不會少一項。
    // （值本身不能和 Spike 比：Spike 有計時器，mtimecmp 預設 0，MTIP 一直是 1；本模型沒有計時器。）
    ASSERT_FALSE(exec(csrrw(0, csr::kMip, t0)).trapped);
    ASSERT_EQ(hart.last_commit().csr_count, 1);
    EXPECT_EQ(hart.last_commit().csr[0].addr, csr::kMip);
    EXPECT_EQ(hart.last_commit().csr[0].value, 0u);
}

TEST_F(InterruptTest, NothingHappensUnlessAllThreeAreOn) {
    hart.set_external_interrupt(true);
    for (const auto& [mie, meie] :
         {std::pair{false, true}, std::pair{true, false}, std::pair{false, false}}) {
        enable(mie, meie);
        const uint32_t pc = hart.pc();
        EXPECT_FALSE(exec(addi(t0, 0, 7)).trapped) << "MIE " << mie << " MEIE " << meie;
        EXPECT_EQ(hart.pc(), pc + 4);
        EXPECT_EQ(hart.reg(t0), 7u);
    }
    enable(true, true);
    hart.set_external_interrupt(false);
    EXPECT_FALSE(exec(addi(t0, 0, 8)).trapped) << "MEIP 沒拉起來";
}

TEST_F(InterruptTest, TakenBeforeTheNextInstruction) {
    enable(true, true);
    hart.set_pc(kCode + 0x40);
    hart.set_reg(t0, 1);
    hart.set_external_interrupt(true);
    const uint64_t instret = static_cast<uint64_t>(get(csr::kMinstret));
    const StepResult r = exec(addi(t0, 0, 99));
    EXPECT_TRUE(r.trapped);
    EXPECT_EQ(r.cause, kExternal);
    EXPECT_EQ(hart.reg(t0), 1u) << "被打斷的那條指令沒有執行";
    EXPECT_EQ(hart.pc(), kHandler);
    EXPECT_EQ(get(csr::kMepc), kCode + 0x40) << "mepc 是還沒執行的那條指令";
    EXPECT_EQ(get(csr::kMcause), kExternal);
    EXPECT_EQ(get(csr::kMtval), 0u);
    EXPECT_EQ(get(csr::kMstatus) & (mstatus::kMie | mstatus::kMpie), mstatus::kMpie)
        << "MIE 關掉、存進 MPIE";
    EXPECT_EQ(static_cast<uint64_t>(get(csr::kMinstret)), instret) << "沒有指令退休";
}

TEST_F(InterruptTest, MretResumesTheInterruptedInstruction) {
    enable(true, true);
    hart.set_pc(kCode + 0x40);
    bus.poke32(kCode + 0x40, addi(t0, 0, 99));
    hart.set_external_interrupt(true);
    ASSERT_TRUE(hart.step().trapped);
    hart.set_external_interrupt(false);  // 處理程式清掉裝置的旗標
    EXPECT_FALSE(exec(mret()).trapped);
    EXPECT_EQ(hart.pc(), kCode + 0x40);
    EXPECT_EQ(get(csr::kMstatus) & mstatus::kMie, mstatus::kMie);
    EXPECT_FALSE(hart.step().trapped);
    EXPECT_EQ(hart.reg(t0), 99u) << "回去之後照常執行";
}

TEST_F(InterruptTest, LevelSignalTrapsAgainIfNotCleared) {
    enable(true, true);
    hart.set_pc(kCode + 0x40);
    bus.poke32(kCode + 0x40, addi(t0, 0, 99));
    hart.set_external_interrupt(true);
    ASSERT_TRUE(hart.step().trapped);
    EXPECT_FALSE(exec(mret()).trapped);  // 沒清旗標就回去
    const StepResult r = hart.step();
    EXPECT_TRUE(r.trapped) << "位準訊號還在：又進 trap";
    EXPECT_EQ(r.cause, kExternal);
}

TEST_F(InterruptTest, InsideTheHandlerInterruptsAreOff) {
    enable(true, true);
    hart.set_external_interrupt(true);
    ASSERT_TRUE(exec(addi(t0, 0, 5)).trapped);
    EXPECT_EQ(get(csr::kMcause), kExternal);
    EXPECT_FALSE(exec(addi(t0, 0, 5)).trapped)
        << "進 trap 時 MIE 關了：處理程式不會被同一個中斷打斷";
}

constexpr uint32_t kWfi = 0x10500073u;

TEST_F(InterruptTest, WfiStopsUntilSomethingIsPending) {
    enable(false, true);  // MIE = 0：只叫醒，不進 trap
    const uint32_t pc = hart.pc();
    const uint32_t instret = get(csr::kMinstret), cycle = get(csr::kMcycle);
    for (int k = 0; k < 5; ++k) {
        const StepResult r = exec(kWfi);
        EXPECT_TRUE(r.waiting);
        EXPECT_FALSE(r.trapped);
        EXPECT_EQ(hart.pc(), pc) << "停在原地";
    }
    EXPECT_EQ(get(csr::kMinstret), instret) << "停住的步沒有退休";
    EXPECT_EQ(get(csr::kMcycle), cycle);
    hart.set_external_interrupt(true);
    const StepResult r = exec(kWfi);
    EXPECT_FALSE(r.waiting || r.trapped);
    EXPECT_EQ(hart.pc(), pc + 4);
    EXPECT_EQ(get(csr::kMinstret), instret + 1) << "醒來的那一步 wfi 才退休";
    EXPECT_FALSE(exec(addi(t0, 0, 5)).trapped) << "MIE = 0：不進 trap";
}

TEST_F(InterruptTest, WfiDoesNotStopWhenSomethingIsAlreadyPending) {
    enable(false, true);
    hart.set_external_interrupt(true);
    EXPECT_FALSE(exec(kWfi).waiting);
}

TEST_F(InterruptTest, WfiIgnoresWhatIsNotEnabled) {
    enable(true, false);  // MEIE = 0：待決也叫不醒
    hart.set_external_interrupt(true);
    EXPECT_TRUE(exec(kWfi).waiting);
}

// 特權規格：停住之後才來的中斷，mepc 是 wfi 的下一條；wfi 還沒開始就在的，mepc 是 wfi 自己。
TEST_F(InterruptTest, MepcAfterWakingUp) {
    enable(true, true);
    const uint32_t pc = hart.pc();
    ASSERT_TRUE(exec(kWfi).waiting);
    hart.set_external_interrupt(true);
    EXPECT_FALSE(exec(kWfi).trapped) << "先讓 wfi 退休";
    EXPECT_TRUE(exec(addi(t0, 0, 5)).trapped);
    EXPECT_EQ(get(csr::kMepc), pc + 4);

    hart.set_pc(kCode + 0x40);
    enable(true, true);
    EXPECT_TRUE(exec(kWfi).trapped);
    EXPECT_EQ(get(csr::kMepc), kCode + 0x40);
}

TEST_F(InterruptTest, ExternalThenSoftwareThenTimer) {
    namespace mip = bitexact::mip;
    constexpr uint32_t all = mip::kMeip | mip::kMsip | mip::kMtip;
    const struct {
        uint32_t pending, enabled, cause;
    } rows[] = {
        {all, all, 0x8000000Bu},
        {mip::kMsip | mip::kMtip, all, 0x80000003u},
        {mip::kMtip, all, 0x80000007u},
        {all, mip::kMsip | mip::kMtip, 0x80000003u},  // 沒有致能的不算
        {all, mip::kMtip, 0x80000007u},
    };
    for (const auto& r : rows) {
        hart.csrs().write(csr::kMstatus, mstatus::kMie);
        hart.csrs().write(csr::kMie, r.enabled);
        hart.set_interrupts(r.pending);
        const StepResult s = exec(addi(t0, 0, 5));
        EXPECT_TRUE(s.trapped);
        EXPECT_EQ(get(csr::kMcause), r.cause);
    }
    hart.csrs().write(csr::kMstatus, mstatus::kMie);
    hart.csrs().write(csr::kMie, 0);
    EXPECT_FALSE(exec(addi(t0, 0, 5)).trapped);
}

}  // namespace
