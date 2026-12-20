// Hart 的單元測試：接假匯流排（fake_bus.h），一條一條餵指令。
//
// 指令字由 encode.h 照規格的格式圖拼出來，不經過解碼器的程式碼；
// 期望值照非特權規格第 2 章的文字算，不照 Hart 的實作。
#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "bitexact/bus.h"
#include "bitexact/hart.h"
#include "bitexact/ram.h"
#include "encode.h"
#include "fake_bus.h"

using bitexact::Hart;
using bitexact::StepResult;
namespace cause = bitexact::cause;

namespace {

constexpr uint32_t kCode = 0x80000000u;  // 程式放這裡（也是 reset PC）
constexpr uint32_t kData = 0x00001000u;  // 資料放這裡（低於 kCode，假匯流排用位址分辨取指令與資料）

// 暫存器編號，讓測試讀起來像組語。
constexpr uint32_t x0 = 0, ra = 1, t0 = 5, t1 = 6, t2 = 7;

class HartTest : public ::testing::Test {
  protected:
    // 把一條指令放在目前的 PC，執行一步。
    StepResult exec(uint32_t insn) {
        bus.poke32(hart.pc(), insn);
        return hart.step();
    }
    // 兩個來源暫存器先設好，執行 insn，回傳 t2（rd）的值。
    uint32_t alu(uint32_t insn, uint32_t a, uint32_t b = 0) {
        hart.set_reg(t0, a);
        hart.set_reg(t1, b);
        const uint32_t pc0 = hart.pc();
        const StepResult r = exec(insn);
        EXPECT_FALSE(r.trapped) << "cause " << r.cause;
        EXPECT_EQ(hart.pc(), pc0 + 4);
        return hart.reg(t2);
    }
    // 例外發生時：進入 trap（mepc = 出事的指令、mcause、mtval，PC 跳到 mtvec）。
    // 檢查完把 PC 放回出事的指令，讓測試接著在同一個位址放下一條指令（像處理程式直接返回）。
    void expect_trap(const StepResult& r, uint32_t c, uint32_t tval, uint32_t pc_before) {
        EXPECT_TRUE(r.trapped);
        EXPECT_EQ(r.cause, c);
        EXPECT_EQ(r.tval, tval);
        EXPECT_EQ(hart.pc(), kHandler);
        EXPECT_EQ(csr(bitexact::csr::kMepc), pc_before);
        EXPECT_EQ(csr(bitexact::csr::kMcause), c);
        EXPECT_EQ(csr(bitexact::csr::kMtval), tval);
        hart.set_pc(pc_before);
    }
    uint32_t csr(uint16_t addr) {
        uint32_t v = 0;
        EXPECT_TRUE(hart.csrs().read(addr, v)) << std::hex << addr;
        return v;
    }

    // 處理程式的位址：和程式、資料都不重疊。
    static constexpr uint32_t kHandler = kCode + 0x8000;

    FakeBus bus;
    Hart hart{bus};

    HartTest() { hart.csrs().write(bitexact::csr::kMtvec, kHandler); }
};

// ---------- 重置狀態與 x0 ----------

TEST_F(HartTest, ResetState) {
    EXPECT_EQ(hart.pc(), kCode);
    for (unsigned i = 0; i < 32; ++i) EXPECT_EQ(hart.reg(i), 0u) << "x" << i;
}

TEST_F(HartTest, X0StaysZero) {
    hart.set_reg(x0, 123);
    EXPECT_EQ(hart.reg(x0), 0u);
    exec(enc::addi(x0, x0, 5));
    EXPECT_EQ(hart.reg(x0), 0u);
    exec(enc::lui(x0, 0xFFFFF));
    EXPECT_EQ(hart.reg(x0), 0u);
    bus.poke32(kData, 0xDEADBEEF);
    hart.set_reg(t0, kData);
    exec(enc::lw(x0, t0, 0));
    EXPECT_EQ(hart.reg(x0), 0u);
    exec(enc::jal(x0, 8));  // 「j」：連結到 x0 等於不連結
    EXPECT_EQ(hart.reg(x0), 0u);
}

TEST_F(HartTest, RegisterIndexOutOfRangeThrows) {
    // 暫存器只有 x0–x31。超出範圍是呼叫端的程式錯誤（例如之後的 ELF 載入器、差分比對），
    // 要當場失敗，不能寫到陣列外面，也不能被截成 8 位元後寫到別的暫存器（261 → x5）。
    EXPECT_THROW(hart.set_reg(32, 1), std::out_of_range);
    EXPECT_THROW(hart.set_reg(261, 1), std::out_of_range);
    EXPECT_EQ(hart.reg(5), 0u);
    EXPECT_THROW(static_cast<void>(hart.reg(32)), std::out_of_range);
}

// ---------- R 型 ALU ----------

TEST_F(HartTest, AddSub) {
    EXPECT_EQ(alu(enc::add(t2, t0, t1), 1, 2), 3u);
    EXPECT_EQ(alu(enc::add(t2, t0, t1), 0x7FFFFFFF, 1), 0x80000000u);  // 有號溢位：照樣繞回
    EXPECT_EQ(alu(enc::add(t2, t0, t1), 0xFFFFFFFF, 1), 0u);
    EXPECT_EQ(alu(enc::sub(t2, t0, t1), 0, 1), 0xFFFFFFFFu);
    EXPECT_EQ(alu(enc::sub(t2, t0, t1), 0x80000000, 1), 0x7FFFFFFFu);
    EXPECT_EQ(alu(enc::sub(t2, t0, t1), 5, 5), 0u);
}

TEST_F(HartTest, Logic) {
    EXPECT_EQ(alu(enc::xor_(t2, t0, t1), 0xF0F0F0F0, 0xFF00FF00), 0x0FF00FF0u);
    EXPECT_EQ(alu(enc::or_(t2, t0, t1), 0xF0F0F0F0, 0xFF00FF00), 0xFFF0FFF0u);
    EXPECT_EQ(alu(enc::and_(t2, t0, t1), 0xF0F0F0F0, 0xFF00FF00), 0xF000F000u);
}

TEST_F(HartTest, SltSignedVsUnsigned) {
    EXPECT_EQ(alu(enc::slt(t2, t0, t1), 0xFFFFFFFF, 1), 1u);   // -1 < 1
    EXPECT_EQ(alu(enc::sltu(t2, t0, t1), 0xFFFFFFFF, 1), 0u);  // 4294967295 > 1
    EXPECT_EQ(alu(enc::slt(t2, t0, t1), 1, 0xFFFFFFFF), 0u);
    EXPECT_EQ(alu(enc::sltu(t2, t0, t1), 1, 0xFFFFFFFF), 1u);
    EXPECT_EQ(alu(enc::slt(t2, t0, t1), 0x80000000, 0x7FFFFFFF), 1u);  // 最小負數 < 最大正數
    EXPECT_EQ(alu(enc::sltu(t2, t0, t1), 0x80000000, 0x7FFFFFFF), 0u);
    EXPECT_EQ(alu(enc::slt(t2, t0, t1), 7, 7), 0u);
    EXPECT_EQ(alu(enc::sltu(t2, t0, t1), 7, 7), 0u);
}

TEST_F(HartTest, ShiftRegister) {
    EXPECT_EQ(alu(enc::sll(t2, t0, t1), 1, 31), 0x80000000u);
    EXPECT_EQ(alu(enc::sll(t2, t0, t1), 1, 33), 2u);          // 只看低 5 位元：33 → 1
    EXPECT_EQ(alu(enc::sll(t2, t0, t1), 3, 0xFFFFFFE0), 3u);  // 低 5 位元是 0
    EXPECT_EQ(alu(enc::srl(t2, t0, t1), 0x80000000, 31), 1u);
    EXPECT_EQ(alu(enc::srl(t2, t0, t1), 0x80000000, 36), 0x08000000u);
    EXPECT_EQ(alu(enc::sra(t2, t0, t1), 0x80000000, 31), 0xFFFFFFFFu);  // 補符號位
    EXPECT_EQ(alu(enc::sra(t2, t0, t1), 0x80000000, 4), 0xF8000000u);
    EXPECT_EQ(alu(enc::sra(t2, t0, t1), 0x40000000, 4), 0x04000000u);   // 正數補 0
    EXPECT_EQ(alu(enc::sra(t2, t0, t1), 0x80000000, 32), 0x80000000u);  // 32 → 0
}

// ---------- I 型 ALU ----------

TEST_F(HartTest, AddiImmediateRange) {
    EXPECT_EQ(alu(enc::addi(t2, t0, -1), 10), 9u);
    EXPECT_EQ(alu(enc::addi(t2, t0, 2047), 0), 2047u);
    EXPECT_EQ(alu(enc::addi(t2, t0, -2048), 0), 0xFFFFF800u);
    EXPECT_EQ(alu(enc::addi(t2, t0, 1), 0x7FFFFFFF), 0x80000000u);
}

TEST_F(HartTest, SltiSltiu) {
    EXPECT_EQ(alu(enc::slti(t2, t0, -1), 0xFFFFFFFE), 1u);  // -2 < -1
    EXPECT_EQ(alu(enc::slti(t2, t0, -1), 0), 0u);
    // SLTIU 的立即數先符號延伸再當無號數比：-1 → 0xFFFFFFFF，所以除了它自己之外都「小於」。
    EXPECT_EQ(alu(enc::sltiu(t2, t0, -1), 0xFFFFFFFE), 1u);
    EXPECT_EQ(alu(enc::sltiu(t2, t0, -1), 0xFFFFFFFF), 0u);
    EXPECT_EQ(alu(enc::sltiu(t2, t0, 1), 0), 1u);  // 「seqz」的寫法
    EXPECT_EQ(alu(enc::sltiu(t2, t0, 1), 5), 0u);
    // 有號和無號的答案不同的兩組：
    EXPECT_EQ(alu(enc::sltiu(t2, t0, 1), 0xFFFFFFFF), 0u);  // 無號：4294967295 不小於 1
    EXPECT_EQ(alu(enc::slti(t2, t0, 1), 0xFFFFFFFF), 1u);   // 有號：-1 < 1
    EXPECT_EQ(alu(enc::sltiu(t2, t0, -1), 1), 1u);          // 無號：1 < 0xFFFFFFFF
    EXPECT_EQ(alu(enc::slti(t2, t0, -1), 1), 0u);           // 有號：1 不小於 -1
}

TEST_F(HartTest, LogicImmediateSignExtends) {
    EXPECT_EQ(alu(enc::xori(t2, t0, -1), 0x12345678), 0xEDCBA987u);  // 「not」
    EXPECT_EQ(alu(enc::ori(t2, t0, -16), 0x3), 0xFFFFFFF3u);
    EXPECT_EQ(alu(enc::andi(t2, t0, -16), 0xFFFFFFFF), 0xFFFFFFF0u);
    EXPECT_EQ(alu(enc::andi(t2, t0, 0x7FF), 0xFFFFFFFF), 0x7FFu);
}

TEST_F(HartTest, ShiftImmediate) {
    EXPECT_EQ(alu(enc::slli(t2, t0, 31), 1), 0x80000000u);
    EXPECT_EQ(alu(enc::slli(t2, t0, 0), 0xABCD), 0xABCDu);
    EXPECT_EQ(alu(enc::srli(t2, t0, 31), 0x80000000), 1u);
    EXPECT_EQ(alu(enc::srai(t2, t0, 31), 0x80000000), 0xFFFFFFFFu);
    EXPECT_EQ(alu(enc::srai(t2, t0, 1), 0x7FFFFFFE), 0x3FFFFFFFu);
}

// ---------- U 型 ----------

TEST_F(HartTest, LuiAuipc) {
    exec(enc::lui(t2, 0xFFFFF));
    EXPECT_EQ(hart.reg(t2), 0xFFFFF000u);
    EXPECT_EQ(hart.pc(), kCode + 4);
    exec(enc::auipc(t2, 0x00001));  // PC 現在是 kCode + 4
    EXPECT_EQ(hart.reg(t2), kCode + 4 + 0x1000);
    exec(enc::auipc(t2, 0x80000));  // 0x80000008 + 0x80000000 繞回
    EXPECT_EQ(hart.reg(t2), 0x00000008u);
}

// ---------- 分支 ----------

struct BranchCase {
    const char* name;
    uint32_t (*make)(uint32_t, uint32_t, int32_t);
    uint32_t a, b;
    bool taken;
};

TEST_F(HartTest, BranchConditions) {
    const BranchCase cases[] = {
        {"beq =", enc::beq, 5, 5, true},
        {"beq !=", enc::beq, 5, 6, false},
        {"bne !=", enc::bne, 5, 6, true},
        {"bne =", enc::bne, 5, 5, false},
        {"blt -1<1", enc::blt, 0xFFFFFFFF, 1, true},
        {"blt 1<-1", enc::blt, 1, 0xFFFFFFFF, false},
        {"blt =", enc::blt, 3, 3, false},
        {"bge 1>=-1", enc::bge, 1, 0xFFFFFFFF, true},
        {"bge =", enc::bge, 3, 3, true},
        {"bge -1>=1", enc::bge, 0xFFFFFFFF, 1, false},
        {"bltu 1<big", enc::bltu, 1, 0xFFFFFFFF, true},
        {"bltu big<1", enc::bltu, 0xFFFFFFFF, 1, false},
        {"bgeu big>=1", enc::bgeu, 0xFFFFFFFF, 1, true},
        {"bgeu =", enc::bgeu, 0, 0, true},
        {"bgeu 1>=big", enc::bgeu, 1, 0xFFFFFFFF, false},
    };
    for (const auto& c : cases) {
        hart.set_pc(kCode + 0x100);
        hart.set_reg(t0, c.a);
        hart.set_reg(t1, c.b);
        const StepResult r = exec(c.make(t0, t1, 16));
        EXPECT_FALSE(r.trapped) << c.name;
        EXPECT_EQ(hart.pc(), kCode + 0x100 + (c.taken ? 16u : 4u)) << c.name;
    }
}

TEST_F(HartTest, BranchBackwardAndFarOffsets) {
    hart.set_pc(kCode + 0x2000);
    exec(enc::beq(x0, x0, -8));
    EXPECT_EQ(hart.pc(), kCode + 0x2000 - 8);
    hart.set_pc(kCode + 0x2000);
    exec(enc::beq(x0, x0, -4096));  // B 型最遠往後
    EXPECT_EQ(hart.pc(), kCode + 0x2000 - 4096);
    hart.set_pc(kCode + 0x2000);
    exec(enc::beq(x0, x0, 4092));  // B 型能編到 +4094，但目標要 4 對齊，所以最遠是 +4092
    EXPECT_EQ(hart.pc(), kCode + 0x2000 + 4092);
}

TEST_F(HartTest, TakenBranchToMisalignedTargetTraps) {
    // 沒有 C 擴充時，指令必須 4 位元組對齊。往 PC+2 跳的分支在「跳」的時候才出錯。
    const StepResult r = exec(enc::beq(x0, x0, 2));
    expect_trap(r, cause::kInstrAddrMisaligned, kCode + 2, kCode);
    // 不跳的話什麼事都沒有。
    const StepResult r2 = exec(enc::bne(x0, x0, 2));
    EXPECT_FALSE(r2.trapped);
    EXPECT_EQ(hart.pc(), kCode + 4);
}

// ---------- 跳躍 ----------

TEST_F(HartTest, JalLinksAndJumps) {
    exec(enc::jal(ra, 0x100));
    EXPECT_EQ(hart.reg(ra), kCode + 4);
    EXPECT_EQ(hart.pc(), kCode + 0x100);
    exec(enc::jal(ra, -0x80));
    EXPECT_EQ(hart.reg(ra), kCode + 0x104);
    EXPECT_EQ(hart.pc(), kCode + 0x80);
}

TEST_F(HartTest, JalrClearsLowBit) {
    hart.set_reg(t0, kCode + 0x201);  // 目標是奇數：最低位元被清掉，不算未對齊
    exec(enc::jalr(ra, t0, 0));
    EXPECT_EQ(hart.pc(), kCode + 0x200);
    EXPECT_EQ(hart.reg(ra), kCode + 4);
    hart.set_reg(t0, kCode + 0x300);
    exec(enc::jalr(ra, t0, -3));  // 0x2FD → 清最低位 → 0x2FC
    EXPECT_EQ(hart.pc(), kCode + 0x2FC);
}

TEST_F(HartTest, JalrWithRdEqualRs1UsesOldValue) {
    // jalr t0, 8(t0)：目標要用「寫回之前」的 t0 算。先寫 rd 再算目標就會跳錯。
    hart.set_reg(t0, kCode + 0x400);
    exec(enc::jalr(t0, t0, 8));
    EXPECT_EQ(hart.pc(), kCode + 0x408);
    EXPECT_EQ(hart.reg(t0), kCode + 4);
}

TEST_F(HartTest, JumpToMisalignedTargetTrapsWithoutLinking) {
    hart.set_reg(t0, kCode + 0x202);
    hart.set_reg(ra, 0xCAFE);
    const StepResult r = exec(enc::jalr(ra, t0, 0));
    expect_trap(r, cause::kInstrAddrMisaligned, kCode + 0x202, kCode);
    EXPECT_EQ(hart.reg(ra), 0xCAFEu);  // 例外的指令不能改暫存器
    const StepResult r2 = exec(enc::jal(ra, 6));
    expect_trap(r2, cause::kInstrAddrMisaligned, kCode + 6, kCode);
    EXPECT_EQ(hart.reg(ra), 0xCAFEu);
}

// ---------- 載入 ----------

TEST_F(HartTest, LoadsSignAndZeroExtend) {
    bus.poke32(kData, 0x80017F80);  // 位元組（低到高）：80 7F 01 80
    hart.set_reg(t0, kData);
    struct {
        uint32_t insn;
        uint32_t want;
        unsigned size;
    } cases[] = {
        {enc::lb(t2, t0, 0), 0xFFFFFF80u, 1}, {enc::lbu(t2, t0, 0), 0x00000080u, 1},
        {enc::lb(t2, t0, 1), 0x0000007Fu, 1}, {enc::lbu(t2, t0, 3), 0x00000080u, 1},
        {enc::lh(t2, t0, 2), 0xFFFF8001u, 2}, {enc::lhu(t2, t0, 2), 0x00008001u, 2},
        {enc::lh(t2, t0, 0), 0x00007F80u, 2}, {enc::lw(t2, t0, 0), 0x80017F80u, 4},
    };
    for (const auto& c : cases) {
        bus.log.clear();
        hart.set_reg(t2, 0x55555555);
        exec(c.insn);
        EXPECT_EQ(hart.reg(t2), c.want) << std::hex << c.insn;
        const auto d = bus.data_accesses(kCode);
        ASSERT_EQ(d.size(), 1u);
        EXPECT_FALSE(d[0].write);
        EXPECT_EQ(d[0].size, c.size);  // 位元組數交給匯流排，符號延伸 Hart 自己做
    }
}

TEST_F(HartTest, LoadUsesNegativeOffsetAndLittleEndian) {
    bus.poke32(kData, 0x11223344);
    hart.set_reg(t0, kData + 4);
    exec(enc::lbu(t2, t0, -4));
    EXPECT_EQ(hart.reg(t2), 0x44u);  // 小端序：最低位址放最低位元組
    exec(enc::lbu(t2, t0, -1));
    EXPECT_EQ(hart.reg(t2), 0x11u);
}

// ---------- 儲存 ----------

TEST_F(HartTest, StoresTouchOnlyTheirBytes) {
    hart.set_reg(t0, kData);
    hart.set_reg(t1, 0x12345678);

    bus.poke32(kData, 0xAAAAAAAA);
    exec(enc::sb(t1, t0, 1));
    EXPECT_EQ(bus.peek32(kData), 0xAAAA78AAu);

    bus.poke32(kData, 0xAAAAAAAA);
    exec(enc::sh(t1, t0, 2));
    EXPECT_EQ(bus.peek32(kData), 0x5678AAAAu);

    bus.poke32(kData, 0xAAAAAAAA);
    bus.log.clear();
    exec(enc::sw(t1, t0, 0));
    EXPECT_EQ(bus.peek32(kData), 0x12345678u);
    const auto d = bus.data_accesses(kCode);
    ASSERT_EQ(d.size(), 1u);
    EXPECT_TRUE(d[0].write);
    EXPECT_EQ(d[0].size, 4u);

    bus.poke32(kData + 4, 0);
    exec(enc::sb(t1, t0, 7));  // 也測一次正的位移
    EXPECT_EQ(bus.peek(kData + 7), 0x78u);
    EXPECT_EQ(bus.peek(kData + 6), 0x00u);
}

TEST_F(HartTest, MisalignedLoadStoreTraps) {
    hart.set_reg(t0, kData);
    hart.set_reg(t2, 0x55);
    expect_trap(exec(enc::lw(t2, t0, 2)), cause::kLoadAddrMisaligned, kData + 2, kCode);
    expect_trap(exec(enc::lh(t2, t0, 1)), cause::kLoadAddrMisaligned, kData + 1, kCode);
    expect_trap(exec(enc::lhu(t2, t0, 3)), cause::kLoadAddrMisaligned, kData + 3, kCode);
    EXPECT_EQ(hart.reg(t2), 0x55u);
    bus.poke32(kData, 0xAAAAAAAA);
    expect_trap(exec(enc::sw(t1, t0, 1)), cause::kStoreAddrMisaligned, kData + 1, kCode);
    expect_trap(exec(enc::sh(t1, t0, 3)), cause::kStoreAddrMisaligned, kData + 3, kCode);
    EXPECT_EQ(bus.peek32(kData), 0xAAAAAAAAu);
    EXPECT_TRUE(bus.data_accesses(kCode).empty());  // 未對齊的存取不會送上匯流排
    // 單一位元組永遠對齊。
    EXPECT_FALSE(exec(enc::lb(t2, t0, 3)).trapped);
}

// ---------- 匯流排錯誤 ----------

TEST_F(HartTest, BusFaultsBecomeAccessFaults) {
    bus.faults.insert(kData);
    hart.set_reg(t0, kData);
    hart.set_reg(t2, 0x55);
    expect_trap(exec(enc::lw(t2, t0, 0)), cause::kLoadAccessFault, kData, kCode);
    EXPECT_EQ(hart.reg(t2), 0x55u);
    expect_trap(exec(enc::sb(t1, t0, 0)), cause::kStoreAccessFault, kData, kCode);

    bus.faults.insert(kCode + 0x40);
    hart.set_pc(kCode + 0x40);
    expect_trap(hart.step(), cause::kInstrAccessFault, kCode + 0x40, kCode + 0x40);
}

TEST_F(HartTest, MisalignedPcTrapsBeforeFetch) {
    hart.set_pc(kCode + 2);
    bus.log.clear();
    const StepResult r = hart.step();
    EXPECT_TRUE(r.trapped);
    EXPECT_EQ(r.cause, cause::kInstrAddrMisaligned);
    EXPECT_EQ(csr(bitexact::csr::kMtval), kCode + 2);
    EXPECT_EQ(hart.pc(), kHandler);
    EXPECT_TRUE(bus.log.empty());
    // mepc 的低 2 位元固定是 0（沒有 C 擴充），所以記不住 kCode + 2；真實程式也到不了這個狀態：
    // 跳躍和分支在跳之前就會因為目標未對齊而報例外。
}

// ---------- 系統類指令 ----------

TEST_F(HartTest, IllegalInstructionReportsInstructionWord) {
    expect_trap(exec(0x00000000), cause::kIllegalInstr, 0x00000000, kCode);
    expect_trap(exec(0xFFFFFFFF), cause::kIllegalInstr, 0xFFFFFFFF, kCode);
    const uint32_t reserved = enc::r(0x02, t1, t0, 0, t2, 0x33);  // OP 的 funct7 = 0000010：保留
    expect_trap(exec(reserved), cause::kIllegalInstr, reserved, kCode);
}

TEST_F(HartTest, EcallEbreak) {
    expect_trap(exec(enc::ecall()), cause::kEcallFromM, 0, kCode);
    expect_trap(exec(enc::ebreak()), cause::kBreakpoint, kCode, kCode);
}

TEST_F(HartTest, FenceIsNop) {
    hart.set_reg(t0, 7);
    const StepResult r = exec(enc::fence());
    EXPECT_FALSE(r.trapped);
    EXPECT_EQ(hart.pc(), kCode + 4);
    EXPECT_EQ(hart.reg(t0), 7u);
    EXPECT_FALSE(exec(0x0000100F).trapped);  // fence.i
}

// ---------- 驗收：真的組譯出來的程式 ----------

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

TEST(HartProgram, SumOneToTen) {
    const auto image = read_file(std::string(BITEXACT_ASM_DIR) + "/sum_1_to_10.bin");
    ASSERT_GE(image.size(), 8u);
    ASSERT_EQ(image.size() % 4, 0u);

    bitexact::Ram ram(64 * 1024);
    ram.load(0, image);
    bitexact::SystemBus bus;
    bus.map(kCode, ram);
    Hart hart(bus);

    // 最後一個字是 `j done`（jal x0, 0 = 0x0000006f）：PC 走到那裡就算跑完。
    const uint32_t done = kCode + static_cast<uint32_t>(image.size()) - 4;
    uint32_t last = 0;
    ASSERT_EQ(ram.read(done - kCode, 4, last), bitexact::MemResult::Ok);
    ASSERT_EQ(last, 0x0000006Fu);

    int steps = 0;
    while (hart.pc() != done && steps < 1000) {
        const StepResult r = hart.step();
        ASSERT_FALSE(r.trapped) << "cause " << r.cause << " at pc 0x" << std::hex << hart.pc();
        ++steps;
    }
    EXPECT_EQ(hart.pc(), done);
    EXPECT_EQ(hart.reg(10), 55u);  // a0
    EXPECT_EQ(steps, 3 + 3 * 10);  // 3 條初始化 + 迴圈 10 圈 × 3 條
}

}  // namespace
