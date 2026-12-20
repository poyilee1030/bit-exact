// CSR：CsrFile 本身（重置值、合法化、唯讀、不存在、計數器），以及 Hart 執行 Zicsr 的 6 條指令。
//
// 期望值照特權規格各 CSR 的欄位說明算；指令字由 encode.h 拼。
#include <gtest/gtest.h>

#include <cstdint>

#include "bitexact/csr.h"
#include "bitexact/hart.h"
#include "encode.h"
#include "fake_bus.h"

using bitexact::CsrFile;
using bitexact::Hart;
using bitexact::StepResult;
namespace csr = bitexact::csr;
namespace cause = bitexact::cause;

namespace {

uint32_t rd(const CsrFile& f, uint16_t addr) {
    uint32_t v = 0xDEADDEAD;
    EXPECT_TRUE(f.read(addr, v)) << std::hex << addr;
    return v;
}

// ---------- CsrFile ----------

TEST(CsrFile, ResetValues) {
    CsrFile f;
    EXPECT_EQ(rd(f, csr::kMstatus), 0x00001800u);  // 只有 MPP = 11（M-mode）
    EXPECT_EQ(rd(f, csr::kMisa), 0x40001100u);     // MXL = 1（32 位元）、I、M
    EXPECT_EQ(rd(f, csr::kMhartid), 0u);
    EXPECT_EQ(rd(f, csr::kMvendorid), 0u);
    EXPECT_EQ(rd(f, csr::kMarchid), 0u);
    EXPECT_EQ(rd(f, csr::kMimpid), 0u);
    for (uint16_t a : {csr::kMie, csr::kMtvec, csr::kMscratch, csr::kMepc, csr::kMcause,
                       csr::kMtval, csr::kMcycle, csr::kMinstret, csr::kMcycleh, csr::kMinstreth})
        EXPECT_EQ(rd(f, a), 0u) << std::hex << a;
}

TEST(CsrFile, PlainRegistersKeepEveryBit) {
    CsrFile f;
    for (uint16_t a : {csr::kMscratch, csr::kMcause, csr::kMtval}) {
        ASSERT_TRUE(f.write(a, 0xA5A5F00F));
        EXPECT_EQ(rd(f, a), 0xA5A5F00Fu) << std::hex << a;
    }
}

TEST(CsrFile, WarlFieldsAreLegalized) {
    CsrFile f;
    // mtvec：只支援 direct 模式（MODE = 0），低 2 位元讀回 0。
    ASSERT_TRUE(f.write(csr::kMtvec, 0x80000103));
    EXPECT_EQ(rd(f, csr::kMtvec), 0x80000100u);
    // mepc：沒有 C 擴充，指令 4 位元組對齊，低 2 位元讀回 0。
    ASSERT_TRUE(f.write(csr::kMepc, 0x80000007));
    EXPECT_EQ(rd(f, csr::kMepc), 0x80000004u);
    // mstatus：只有 MIE、MPIE 寫得進去；MPP 固定 11。
    ASSERT_TRUE(f.write(csr::kMstatus, 0xFFFFFFFF));
    EXPECT_EQ(rd(f, csr::kMstatus), 0x00001888u);
    ASSERT_TRUE(f.write(csr::kMstatus, 0));
    EXPECT_EQ(rd(f, csr::kMstatus), 0x00001800u);
    // mie：沒有 S-mode，只有 MSIE、MTIE、MEIE（bit 3、7、11）。
    ASSERT_TRUE(f.write(csr::kMie, 0xFFFFFFFF));
    EXPECT_EQ(rd(f, csr::kMie), 0x00000888u);
    // misa：可寫，但寫什麼都不改（規格允許 misa 不可改）。
    ASSERT_TRUE(f.write(csr::kMisa, 0));
    EXPECT_EQ(rd(f, csr::kMisa), 0x40001100u);
}

TEST(CsrFile, ReadOnlyCsrsRejectWrites) {
    CsrFile f;
    for (uint16_t a : {csr::kMvendorid, csr::kMarchid, csr::kMimpid, csr::kMhartid})
        EXPECT_FALSE(f.write(a, 0)) << std::hex << a;
}

TEST(CsrFile, UnknownCsrsDoNotExist) {
    CsrFile f;
    uint32_t v = 0x55;
    // satp（S-mode）、medeleg／mideleg（沒有較低特權）、pmpaddr16（只有 16 個 PMP 項目）、
    // mip、time（Step 18 才有計時器）、tdata3、自訂區的 0x7C0。（mstatush 在 Step 7 加上了。）
    for (int a : {0x180, 0x302, 0x303, 0x3C0, 0x344, 0xC01, 0x7A3, 0x7C0}) {
        EXPECT_FALSE(f.read(static_cast<uint16_t>(a), v)) << std::hex << a;
        EXPECT_FALSE(f.write(static_cast<uint16_t>(a), 1)) << std::hex << a;
    }
    EXPECT_EQ(v, 0x55u);  // 讀失敗時不改輸出
}

TEST(CsrFile, UserCountersShadowTheMachineCounters) {
    // Zicntr：cycle、instret（和高半部）是 mcycle、minstret 的唯讀別名（位址 0xC..：唯讀）。
    CsrFile f;
    ASSERT_TRUE(f.write(csr::kMcycle, 0xFFFFFFFE));
    ASSERT_TRUE(f.write(csr::kMinstreth, 7));
    f.retire();
    f.retire();
    EXPECT_EQ(rd(f, csr::kCycle), rd(f, csr::kMcycle));
    EXPECT_EQ(rd(f, csr::kCycleh), rd(f, csr::kMcycleh));
    EXPECT_EQ(rd(f, csr::kInstret), rd(f, csr::kMinstret));
    EXPECT_EQ(rd(f, csr::kInstreth), 7u);
    for (uint16_t a : {csr::kCycle, csr::kCycleh, csr::kInstret, csr::kInstreth})
        EXPECT_FALSE(f.write(a, 0)) << std::hex << a;
}

TEST(CsrFile, PmpCsrsAreWarlStorageWithoutLock) {
    // 16 個 PMP 項目：pmpcfg0–3（每個管 4 項，一項一個位元組）、pmpaddr0–15。
    CsrFile f;
    ASSERT_TRUE(f.write(0x3B0, 0xFFFFFFFF));  // pmpaddr0：粒度 4 位元組，32 位元都存得住
    EXPECT_EQ(rd(f, 0x3B0), 0xFFFFFFFFu);
    ASSERT_TRUE(f.write(0x3BF, 0x12345678));  // pmpaddr15
    EXPECT_EQ(rd(f, 0x3BF), 0x12345678u);
    // 每個位元組只留 R、W、X、A；L（bit 7，鎖定）固定 0，bit 6:5 保留。
    ASSERT_TRUE(f.write(0x3A0, 0xFFFFFFFF));
    EXPECT_EQ(rd(f, 0x3A0), 0x1F1F1F1Fu);
    // R = 0、W = 1 是保留的組合：W 被丟掉（和 Spike 一樣）。
    ASSERT_TRUE(f.write(0x3A3, 0x0A020302));
    EXPECT_EQ(rd(f, 0x3A3), 0x08000300u);
}

TEST(CsrFile, TriggerCsrsReportThatThereAreNoTriggers) {
    // Sdtrig 的最小形式：tselect 只能是 0，tdata1 讀回 0（type = 0：「這裡沒有 trigger」）。
    CsrFile f;
    ASSERT_TRUE(f.write(0x7A0, 0));
    EXPECT_EQ(rd(f, 0x7A0), 0u);
    ASSERT_TRUE(f.write(0x7A0, 3));
    EXPECT_EQ(rd(f, 0x7A0), 0u);
    ASSERT_TRUE(f.write(0x7A1, 0x20000044));  // mcontrol：M-mode、execute
    EXPECT_EQ(rd(f, 0x7A1), 0u);
    ASSERT_TRUE(f.write(0x7A2, 0x80000000));
    EXPECT_EQ(rd(f, 0x7A2), 0u);
}

TEST(CsrFile, TriggerDataCsrsAreConstantButTselectIsARegister) {
    // Spike（--triggers=0）把 tdata1、tdata2 做成常數 0（寫入不改任何狀態），tselect 是會合法化成 0 的暫存器。
    // 逐指令紀錄只印「有狀態」的 CSR 寫入，所以這個差別要分得出來。
    CsrFile f;
    EXPECT_TRUE(f.is_constant(0x7A1));
    EXPECT_TRUE(f.is_constant(0x7A2));
    EXPECT_FALSE(f.is_constant(0x7A0));
    EXPECT_FALSE(f.is_constant(csr::kMscratch));
}

TEST(CsrFile, MstatushExistsOnRv32AndReadsZero) {
    // RV32 的 mstatush（0x310）放 mstatus 的高 32 位元：MBE、SBE（大端序）、MPV、GVA（H 擴充）。
    // 只有小端序、沒有 H：全部固定 0，但 CSR 要存在。
    CsrFile f;
    ASSERT_TRUE(f.write(0x310, 0xFFFFFFFF));
    EXPECT_EQ(rd(f, 0x310), 0u);
    EXPECT_FALSE(f.is_constant(0x310));
}

TEST(CsrFile, McountinhibitStopsTheCounters) {
    // mcountinhibit（0x320）：CY（bit 0）停 mcycle、IR（bit 2）停 minstret；TM（bit 1）沒有對應的計數器，
    // 沒有 hpm 計數器所以 bit 3–31 也固定 0。
    CsrFile f;
    ASSERT_TRUE(f.write(0x320, 0xFFFFFFFF));
    EXPECT_EQ(rd(f, 0x320), 0x5u);
    f.begin_instruction();
    f.retire();  // 寫 mcountinhibit 之後的下一條：兩個都不加
    EXPECT_EQ(rd(f, csr::kMcycle), 0u);
    EXPECT_EQ(rd(f, csr::kMinstret), 0u);
    ASSERT_TRUE(f.write(0x320, 0x4));  // 只停 minstret
    f.begin_instruction();
    f.retire();
    EXPECT_EQ(rd(f, csr::kMcycle), 1u);
    EXPECT_EQ(rd(f, csr::kMinstret), 0u);
    // 寫 mcountinhibit 的那條指令自己照舊值計數（Spike 的 execute.cc 也是在執行前讀 mcountinhibit）。
    f.begin_instruction();
    ASSERT_TRUE(f.write(0x320, 0x0));  // 這條指令執行中解除：它自己還是照「停 minstret」
    f.retire();
    EXPECT_EQ(rd(f, csr::kMinstret), 0u);
    f.begin_instruction();
    f.retire();  // 下一條才生效
    EXPECT_EQ(rd(f, csr::kMinstret), 1u);
}

TEST(CsrFile, CountersCountRetiredInstructions) {
    CsrFile f;
    f.retire();
    f.retire();
    f.discard();  // 例外的指令沒有退休
    EXPECT_EQ(rd(f, csr::kMinstret), 2u);
    EXPECT_EQ(rd(f, csr::kMcycle), 2u);  // 指令集模擬器沒有週期：mcycle 跟著退休的指令走
}

TEST(CsrFile, CountersAre64BitAndAWriteWinsOverTheIncrement) {
    CsrFile f;
    ASSERT_TRUE(f.write(csr::kMinstret, 0xFFFFFFFF));
    f.retire();  // 寫 minstret 的那條指令本身：寫進去的值優先，不加 1
    EXPECT_EQ(rd(f, csr::kMinstret), 0xFFFFFFFFu);
    f.retire();  // 下一條：進位到高半部
    EXPECT_EQ(rd(f, csr::kMinstret), 0u);
    EXPECT_EQ(rd(f, csr::kMinstreth), 1u);
    EXPECT_EQ(rd(f, csr::kMcycle), 2u);  // mcycle 沒被寫，兩次都加

    ASSERT_TRUE(f.write(csr::kMcycleh, 0x12345678));
    f.retire();
    EXPECT_EQ(rd(f, csr::kMcycleh), 0x12345678u);
    EXPECT_EQ(rd(f, csr::kMcycle), 2u);  // 寫高半部也算「寫了 mcycle」
    EXPECT_EQ(rd(f, csr::kMinstret), 1u);

    ASSERT_TRUE(f.write(csr::kMcycle, 7));
    f.discard();  // 寫完卻例外（不會真的發生，但紀錄要清掉）
    f.retire();
    EXPECT_EQ(rd(f, csr::kMcycle), 8u);
}

// ---------- Hart 執行 Zicsr ----------

constexpr uint32_t kCode = 0x80000000u;
constexpr uint32_t kHandler = 0x80008000u;
constexpr uint32_t x0 = 0, t0 = 5, t2 = 7;

class CsrInsnTest : public ::testing::Test {
  protected:
    CsrInsnTest() { hart.csrs().write(csr::kMtvec, kHandler); }
    StepResult exec(uint32_t insn) {
        bus.poke32(hart.pc(), insn);
        return hart.step();
    }
    uint32_t get(uint16_t a) { return rd(hart.csrs(), a); }
    // 非法指令：mcause = 2、mtval = 指令字、PC 在處理程式；rd 沒被寫。
    void expect_illegal(uint32_t insn) {
        const uint32_t pc = hart.pc();
        hart.set_reg(t2, 0x77);
        const StepResult r = exec(insn);
        EXPECT_TRUE(r.trapped) << std::hex << insn;
        EXPECT_EQ(get(csr::kMcause), cause::kIllegalInstr);
        EXPECT_EQ(get(csr::kMtval), insn);
        EXPECT_EQ(get(csr::kMepc), pc);
        EXPECT_EQ(hart.pc(), kHandler);
        EXPECT_EQ(hart.reg(t2), 0x77u);
        hart.set_pc(pc);
    }

    FakeBus bus;
    Hart hart{bus};
};

TEST_F(CsrInsnTest, CsrrwSwaps) {
    hart.csrs().write(csr::kMscratch, 5);
    hart.set_reg(t0, 7);
    EXPECT_FALSE(exec(enc::csrrw(t2, csr::kMscratch, t0)).trapped);
    EXPECT_EQ(hart.reg(t2), 5u);  // 舊值
    EXPECT_EQ(get(csr::kMscratch), 7u);
    EXPECT_EQ(hart.pc(), kCode + 4);
}

TEST_F(CsrInsnTest, CsrrsSetsAndCsrrcClears) {
    hart.csrs().write(csr::kMscratch, 0xF0);
    hart.set_reg(t0, 0x0F);
    exec(enc::csrrs(t2, csr::kMscratch, t0));
    EXPECT_EQ(hart.reg(t2), 0xF0u);
    EXPECT_EQ(get(csr::kMscratch), 0xFFu);
    hart.set_reg(t0, 0xF0);
    exec(enc::csrrc(t2, csr::kMscratch, t0));
    EXPECT_EQ(hart.reg(t2), 0xFFu);
    EXPECT_EQ(get(csr::kMscratch), 0x0Fu);
}

TEST_F(CsrInsnTest, ImmediateForms) {
    exec(enc::csrrwi(t2, csr::kMscratch, 31));
    EXPECT_EQ(get(csr::kMscratch), 31u);
    exec(enc::csrrci(t2, csr::kMscratch, 1));
    EXPECT_EQ(hart.reg(t2), 31u);
    EXPECT_EQ(get(csr::kMscratch), 30u);
    exec(enc::csrrsi(t2, csr::kMscratch, 0x11));
    EXPECT_EQ(get(csr::kMscratch), 31u);
}

TEST_F(CsrInsnTest, CsrrsWithX0ReadsReadOnlyCsrWithoutWriting) {
    // csrr t2, mhartid 就是 csrrs t2, mhartid, x0：rs1 = x0 時不算寫入，唯讀的 CSR 也可以。
    EXPECT_FALSE(exec(enc::csrrs(t2, csr::kMhartid, x0)).trapped);
    EXPECT_EQ(hart.reg(t2), 0u);
    EXPECT_FALSE(exec(enc::csrrsi(t2, csr::kMisa, 0)).trapped);  // zimm = 0 也不算寫入
    EXPECT_EQ(hart.reg(t2), 0x40001100u);
    EXPECT_FALSE(exec(enc::csrrc(t2, csr::kMarchid, x0)).trapped);
}

TEST_F(CsrInsnTest, WritingAReadOnlyCsrIsIllegal) {
    hart.set_reg(t0, 0);
    // rs1 不是 x0 就算「要寫」，即使寫的位元全是 0。
    expect_illegal(enc::csrrs(t2, csr::kMhartid, t0));
    expect_illegal(enc::csrrw(x0, csr::kMhartid, t0));
    expect_illegal(enc::csrrci(t2, csr::kMvendorid, 1));
}

TEST_F(CsrInsnTest, UnknownCsrIsIllegal) {
    expect_illegal(enc::csrrs(t2, 0x180, x0));  // satp：沒有 S-mode
    expect_illegal(enc::csrrw(t2, 0x7C0, t0));
    expect_illegal(enc::csrrwi(x0, 0x302, 0));  // medeleg
}

TEST_F(CsrInsnTest, MinstretSeesOnlyRetiredInstructions) {
    exec(enc::addi(t0, t0, 1));
    exec(enc::addi(t0, t0, 1));
    exec(0x00000000);  // 非法：沒有退休
    hart.set_pc(kCode + 8);
    exec(enc::csrrs(t2, csr::kMinstret, x0));  // 讀到的是它之前退休的數目
    EXPECT_EQ(hart.reg(t2), 2u);
    EXPECT_EQ(get(csr::kMinstret), 3u);
}

TEST_F(CsrInsnTest, WriteFromOutsideAnInstructionDoesNotEatTheNextIncrement) {
    // 模擬器（之後的載入器、差分比對）在兩步之間直接寫計數器：那不是「這條指令寫的」，
    // 下一條指令照常加 1。
    hart.csrs().write(csr::kMinstret, 100);
    hart.csrs().write(csr::kMcycle, 200);
    exec(enc::addi(t0, t0, 1));
    EXPECT_EQ(get(csr::kMinstret), 101u);
    EXPECT_EQ(get(csr::kMcycle), 201u);
}

TEST_F(CsrInsnTest, CsrWriteToMinstretWins) {
    hart.set_reg(t0, 100);
    exec(enc::csrrw(x0, csr::kMinstret, t0));
    exec(enc::csrrs(t2, csr::kMinstret, x0));
    EXPECT_EQ(hart.reg(t2), 100u);
}

}  // namespace
