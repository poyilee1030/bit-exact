// 逐指令紀錄：格式（照 Spike 的 --log-commits）與 Hart 填的內容。
//
// 期望的字串是從 Spike（54903acfd2，--isa=rv32i_zicsr --priv=m --log-commits）跑 riscv-tests
// 時印出來的行抄過來的，不是照本模型的輸出寫的。
#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "bitexact/csr.h"
#include "bitexact/hart.h"
#include "bitexact/trace.h"
#include "encode.h"
#include "fake_bus.h"

using bitexact::Commit;
using bitexact::format_commit;
using bitexact::Hart;

namespace {

TEST(TraceFormat, RegisterWrite) {
    Commit c;
    c.pc = 0x80000050;
    c.insn = 0x00000093;
    c.rd = 1;
    c.rd_value = 0;
    EXPECT_EQ(format_commit(c), "core   0: 3 0x80000050 (0x00000093) x1  0x00000000");
    c.rd = 30;
    c.rd_value = 0x80001044;
    EXPECT_EQ(format_commit(c), "core   0: 3 0x80000050 (0x00000093) x30 0x80001044");
}

TEST(TraceFormat, NothingWritten) {
    Commit c;
    c.pc = 0x8000004c;
    c.insn = 0xff1ff06f;  // j：rd = x0
    EXPECT_EQ(format_commit(c), "core   0: 3 0x8000004c (0xff1ff06f)");
}

TEST(TraceFormat, StoresShowTheValueInItsOwnWidth) {
    Commit c;
    c.pc = 0x800001a8;
    c.insn = 0x00112023;
    c.mem = Commit::Mem::Store;
    c.mem_addr = 0x80002000;
    c.mem_value = 0x00aa00aa;
    c.mem_size = 4;
    EXPECT_EQ(format_commit(c), "core   0: 3 0x800001a8 (0x00112023) mem 0x80002000 0x00aa00aa");
    c.mem_size = 2;
    c.mem_value = 0x00aa;
    EXPECT_EQ(format_commit(c), "core   0: 3 0x800001a8 (0x00112023) mem 0x80002000 0x00aa");
    c.mem_size = 1;
    c.mem_value = 0xaa;
    EXPECT_EQ(format_commit(c), "core   0: 3 0x800001a8 (0x00112023) mem 0x80002000 0xaa");
}

TEST(TraceFormat, LoadsShowOnlyTheAddress) {
    Commit c;
    c.pc = 0x800001ac;
    c.insn = 0x00012703;
    c.rd = 14;
    c.rd_value = 0x00aa00aa;
    c.mem = Commit::Mem::Load;
    c.mem_addr = 0x80002000;
    c.mem_size = 4;
    EXPECT_EQ(format_commit(c),
              "core   0: 3 0x800001ac (0x00012703) x14 0x00aa00aa mem 0x80002000");
}

TEST(TraceFormat, CsrWritesComeAfterTheRegister) {
    Commit c;
    c.pc = 0x800002ac;
    c.insn = 0x34052573;
    c.rd = 10;
    c.rd_value = 0x0bad0000;
    c.csr_count = 1;
    c.csr[0] = {bitexact::csr::kMscratch, 0x0badbeef};
    EXPECT_EQ(format_commit(c),
              "core   0: 3 0x800002ac (0x34052573) x10 0x0bad0000 c832_mscratch 0x0badbeef");
}

TEST(TraceFormat, CsrNamesFollowSpike) {
    EXPECT_STREQ(bitexact::csr_name(0x300), "mstatus");
    EXPECT_STREQ(bitexact::csr_name(0x305), "mtvec");
    EXPECT_STREQ(bitexact::csr_name(0x3A0), "pmpcfg0");
    EXPECT_STREQ(bitexact::csr_name(0x3A3), "pmpcfg3");
    EXPECT_STREQ(bitexact::csr_name(0x3B0), "pmpaddr0");
    EXPECT_STREQ(bitexact::csr_name(0x3BF), "pmpaddr15");
    EXPECT_STREQ(bitexact::csr_name(0xB82), "minstreth");
    EXPECT_STREQ(bitexact::csr_name(0x7A1), "tdata1");
    EXPECT_STREQ(bitexact::csr_name(0x123), "unknown");
}

// --- Hart 填的 Commit -------------------------------------------------------

constexpr uint32_t kCode = 0x80000000u;
constexpr uint32_t kData = 0x00001000u;
constexpr uint32_t t0 = 5, t1 = 6, t2 = 7;

class CommitTest : public ::testing::Test {
  protected:
    const Commit& exec(uint32_t insn) {
        bus.poke32(hart.pc(), insn);
        last = hart.step();
        return hart.last_commit();
    }
    FakeBus bus;
    Hart hart{bus, kCode};
    bitexact::StepResult last;
};

TEST_F(CommitTest, AluWrite) {
    hart.set_reg(t0, 2);
    hart.set_reg(t1, 3);
    const Commit& c = exec(enc::add(t2, t0, t1));
    EXPECT_EQ(c.pc, kCode);
    EXPECT_EQ(c.insn, enc::add(t2, t0, t1));
    EXPECT_EQ(c.rd, t2);
    EXPECT_EQ(c.rd_value, 5u);
    EXPECT_EQ(c.mem, Commit::Mem::None);
    EXPECT_EQ(c.csr_count, 0u);
}

TEST_F(CommitTest, NewInstructionClearsThePreviousOne) {
    hart.set_reg(t0, 1);
    exec(enc::addi(t2, t0, 1));
    const Commit& c = exec(enc::beq(0, 0, 8));  // 不寫任何東西
    EXPECT_EQ(c.rd, 0u);
    EXPECT_EQ(c.pc, kCode + 4);
}

TEST_F(CommitTest, LoadRecordsAddressAndRegister) {
    bus.poke32(kData, 0x000000aa);
    hart.set_reg(t0, kData);
    const Commit& c = exec(enc::lb(t2, t0, 0));
    EXPECT_EQ(c.mem, Commit::Mem::Load);
    EXPECT_EQ(c.mem_addr, kData);
    EXPECT_EQ(c.mem_size, 1u);
    EXPECT_EQ(c.rd, t2);
    EXPECT_EQ(c.rd_value, 0xffffffaau);  // 符號延伸之後的值
}

TEST_F(CommitTest, StoreRecordsOnlyTheBytesWritten) {
    hart.set_reg(t0, kData);
    hart.set_reg(t1, 0x123456aa);
    const Commit& c = exec(enc::sb(t1, t0, 1));
    EXPECT_EQ(c.mem, Commit::Mem::Store);
    EXPECT_EQ(c.mem_addr, kData + 1);
    EXPECT_EQ(c.mem_size, 1u);
    EXPECT_EQ(c.mem_value, 0xaau);
    EXPECT_EQ(c.rd, 0u);
}

TEST_F(CommitTest, CsrWriteRecordsTheLegalizedValue) {
    hart.set_reg(t0, 0x80000007);  // mtvec 的低 2 位元會被清掉（D12）
    const Commit& c = exec(enc::csrrw(t2, bitexact::csr::kMtvec, t0));
    ASSERT_EQ(c.csr_count, 1u);
    EXPECT_EQ(c.csr[0].addr, bitexact::csr::kMtvec);
    EXPECT_EQ(c.csr[0].value, 0x80000004u);
    EXPECT_EQ(c.rd, t2);
    EXPECT_EQ(c.rd_value, 0u);
}

TEST_F(CommitTest, CsrReadOnlyRecordsNoCsrWrite) {
    const Commit& c = exec(enc::csrrs(t2, bitexact::csr::kMisa, 0));
    EXPECT_EQ(c.csr_count, 0u);
    EXPECT_EQ(c.rd_value, 0x40001100u);
}

TEST_F(CommitTest, MretRecordsMstatusAndMstatush) {
    // Spike 印 c768_mstatus 0x00001880 c784_mstatush 0x00000000：MPIE ← 1、MPP 固定 11。
    const Commit& c = exec(enc::mret());
    ASSERT_EQ(c.csr_count, 2u);
    EXPECT_EQ(c.csr[0].addr, bitexact::csr::kMstatus);
    EXPECT_EQ(c.csr[0].value, 0x1880u);
    EXPECT_EQ(c.csr[1].addr, bitexact::csr::kMstatush);
    EXPECT_EQ(c.csr[1].value, 0u);
}

TEST_F(CommitTest, WritesToConstantCsrsAreNotRecorded) {
    hart.set_reg(t0, 3);
    const Commit& sel = exec(enc::csrrw(0, bitexact::csr::kTselect, t0));
    ASSERT_EQ(sel.csr_count, 1u);  // tselect 是暫存器：印「c1952_tselect 0x00000000」
    EXPECT_EQ(sel.csr[0].value, 0u);
    const Commit& data = exec(enc::csrrw(0, bitexact::csr::kTdata1, t0));
    EXPECT_EQ(data.csr_count, 0u);  // tdata1 是常數：Spike 什麼都不印
}

}  // namespace
