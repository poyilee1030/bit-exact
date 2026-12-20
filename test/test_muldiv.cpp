// RV32M：乘除法。
//
// 期望值有兩個來源，都不看 Hart 的實作：
//   1. 規格的表（非特權規格 M 擴充一章，「除以 0 與除法溢位」那張表）：每一格一個測試。
//   2. 這個檔案自己的參考函式：用 int64_t／uint64_t 算，再套上那張表的兩種特殊情形。
//      之後拿參考函式和 Hart 比對一大批邊界值與亂數。
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "bitexact/elf.h"
#include "bitexact/hart.h"
#include "bitexact/system.h"
#include "encode.h"
#include "fake_bus.h"

using bitexact::Hart;

namespace {

constexpr uint32_t kCode = 0x80000000u;
constexpr uint32_t t0 = 5, t1 = 6, t2 = 7;
constexpr uint32_t kMin = 0x80000000u;  // -2^31
constexpr uint32_t kNeg1 = 0xFFFFFFFFu;

int64_t s(uint32_t v) {
    return static_cast<int32_t>(v);
}  // 照二補數解讀成有號
uint64_t u(uint32_t v) {
    return v;
}

// ---- 參考函式 -----------------------------------------------------------------
uint32_t ref_mul(uint32_t a, uint32_t b) {
    return static_cast<uint32_t>(u(a) * u(b));
}
uint32_t ref_mulh(uint32_t a, uint32_t b) {
    return static_cast<uint32_t>((s(a) * s(b)) >> 32);
}
uint32_t ref_mulhsu(uint32_t a, uint32_t b) {
    // |s(a)| ≤ 2^31、u(b) < 2^32：乘積的絕對值 < 2^63，放得進 int64_t。
    return static_cast<uint32_t>((s(a) * static_cast<int64_t>(u(b))) >> 32);
}
uint32_t ref_mulhu(uint32_t a, uint32_t b) {
    return static_cast<uint32_t>((u(a) * u(b)) >> 32);
}
uint32_t ref_div(uint32_t a, uint32_t b) {
    if (b == 0) return kNeg1;                  // 表：除以 0 → -1
    if (a == kMin && b == kNeg1) return kMin;  // 表：溢位 → -2^31
    return static_cast<uint32_t>(s(a) / s(b));  // C++ 的整數除法向 0 取整，和 RISC-V 一樣
}
uint32_t ref_divu(uint32_t a, uint32_t b) {
    return b == 0 ? kNeg1 : a / b;
}
uint32_t ref_rem(uint32_t a, uint32_t b) {
    if (b == 0) return a;                       // 表：除以 0 → 被除數
    if (a == kMin && b == kNeg1) return 0;      // 表：溢位 → 0
    return static_cast<uint32_t>(s(a) % s(b));  // 餘數的正負號跟被除數
}
uint32_t ref_remu(uint32_t a, uint32_t b) {
    return b == 0 ? a : a % b;
}

class MulDivTest : public ::testing::Test {
  protected:
    // t0 = a、t1 = b，執行 insn（rd = t2），回傳 t2。
    uint32_t run(uint32_t insn, uint32_t a, uint32_t b) {
        hart.set_pc(kCode);
        hart.set_reg(t0, a);
        hart.set_reg(t1, b);
        hart.set_reg(t2, 0x5A5A5A5A);
        bus.poke32(kCode, insn);
        const auto r = hart.step();
        EXPECT_FALSE(r.trapped) << std::hex << insn;  // 乘除法永遠不會例外，除以 0 也不會
        EXPECT_EQ(hart.pc(), kCode + 4);
        return hart.reg(t2);
    }
    FakeBus bus;
    Hart hart{bus, kCode};
};

// ---- 1. 規格表：除以 0 ---------------------------------------------------------
TEST_F(MulDivTest, DivideByZeroDoesNotTrap) {
    const uint32_t x = 0x12345678;
    EXPECT_EQ(run(enc::div(t2, t0, t1), x, 0), kNeg1);   // DIV  → -1
    EXPECT_EQ(run(enc::divu(t2, t0, t1), x, 0), kNeg1);  // DIVU → 2^32 - 1
    EXPECT_EQ(run(enc::rem(t2, t0, t1), x, 0), x);       // REM  → 被除數
    EXPECT_EQ(run(enc::remu(t2, t0, t1), x, 0), x);      // REMU → 被除數
}

TEST_F(MulDivTest, DivideByZeroWithNegativeDividend) {
    // 被除數是負數時一樣：DIV 還是 -1（不是「正負無限大」），REM 還是被除數。
    EXPECT_EQ(run(enc::div(t2, t0, t1), kMin, 0), kNeg1);
    EXPECT_EQ(run(enc::rem(t2, t0, t1), kMin, 0), kMin);
    EXPECT_EQ(run(enc::divu(t2, t0, t1), kMin, 0), kNeg1);
    EXPECT_EQ(run(enc::remu(t2, t0, t1), kMin, 0), kMin);
}

// ---- 1. 規格表：有號溢位 -------------------------------------------------------
TEST_F(MulDivTest, SignedOverflow) {
    // -2^31 / -1 = 2^31，32 位元有號數放不下：DIV 得 -2^31、REM 得 0。
    // 在 C++ 裡直接算 INT32_MIN / -1 是未定義行為（x86 上還會當掉）；UBSan 會抓到。
    EXPECT_EQ(run(enc::div(t2, t0, t1), kMin, kNeg1), kMin);
    EXPECT_EQ(run(enc::rem(t2, t0, t1), kMin, kNeg1), 0u);
    // 無號的同一組輸入沒有溢位：0x80000000 / 0xFFFFFFFF = 0，餘 0x80000000。
    EXPECT_EQ(run(enc::divu(t2, t0, t1), kMin, kNeg1), 0u);
    EXPECT_EQ(run(enc::remu(t2, t0, t1), kMin, kNeg1), kMin);
}

// ---- 2. 向 0 取整與餘數的正負號 ---------------------------------------------
TEST_F(MulDivTest, DivisionRoundsTowardZero) {
    const uint32_t m7 = static_cast<uint32_t>(-7), m2 = static_cast<uint32_t>(-2);
    EXPECT_EQ(run(enc::div(t2, t0, t1), 7, 2), 3u);
    EXPECT_EQ(run(enc::div(t2, t0, t1), m7, 2), static_cast<uint32_t>(-3));  // 不是 -4
    EXPECT_EQ(run(enc::rem(t2, t0, t1), m7, 2), static_cast<uint32_t>(-1));  // 跟被除數同號
    EXPECT_EQ(run(enc::rem(t2, t0, t1), 7, m2), 1u);
    EXPECT_EQ(run(enc::div(t2, t0, t1), 7, m2), static_cast<uint32_t>(-3));
}

// ---- 3. 同一組輸入的四種乘法 -------------------------------------------------
TEST_F(MulDivTest, FourMultipliesOnTheSameInputs) {
    // a = -1（0xFFFFFFFF）、b = 0xFFFFFFFF：
    //   有號 × 有號 = 1           → 高 32 位元 0
    //   有號 × 無號 = -(2^32 - 1) → 0xFFFFFFFF_00000001，高 32 位元 0xFFFFFFFF
    //   無號 × 無號 = 2^64 - 2^33 + 1 → 高 32 位元 0xFFFFFFFE
    //   低 32 位元三種都是 1（MUL 不分有號無號）
    EXPECT_EQ(run(enc::mul(t2, t0, t1), kNeg1, kNeg1), 1u);
    EXPECT_EQ(run(enc::mulh(t2, t0, t1), kNeg1, kNeg1), 0u);
    EXPECT_EQ(run(enc::mulhsu(t2, t0, t1), kNeg1, kNeg1), 0xFFFFFFFFu);
    EXPECT_EQ(run(enc::mulhu(t2, t0, t1), kNeg1, kNeg1), 0xFFFFFFFEu);
}

TEST_F(MulDivTest, MulhOfTheLargestMagnitudes) {
    // (-2^31) × (-2^31) = 2^62：高 32 位元 0x40000000。
    EXPECT_EQ(run(enc::mulh(t2, t0, t1), kMin, kMin), 0x40000000u);
    // MULHSU 的第二個運算元是無號：(-2^31) × 2^31 = -2^62 → 0xC0000000。
    EXPECT_EQ(run(enc::mulhsu(t2, t0, t1), kMin, kMin), 0xC0000000u);
    EXPECT_EQ(run(enc::mulhu(t2, t0, t1), kMin, kMin), 0x40000000u);
}

TEST_F(MulDivTest, WritesToX0AreDiscarded) {
    hart.set_reg(t0, 3);
    hart.set_reg(t1, 5);
    bus.poke32(kCode, enc::mul(0, t0, t1));
    hart.step();
    EXPECT_EQ(hart.reg(0), 0u);
}

TEST_F(MulDivTest, SameRegisterAsSourceAndDestination) {
    // rd = rs1 = rs2：兩個來源要在寫回之前讀好。
    hart.set_reg(t0, 0xFFFFFFFE);  // -2
    bus.poke32(kCode, enc::mulh(t0, t0, t0));
    hart.step();
    EXPECT_EQ(hart.reg(t0), 0u);  // (-2)×(-2) = 4，高 32 位元 0
}

// ---- 4. 和參考函式比對：邊界值兩兩組合 + 亂數 ---------------------------------
TEST_F(MulDivTest, MatchesTheReferenceOnEdgesAndRandomInputs) {
    std::vector<uint32_t> vals = {0,          1,          2,          3,
                                  0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFF,
                                  0xFFFFFFFE, 0x0000FFFF, 0x00010000, 0xFFFF0000,
                                  0x55555555, 0xAAAAAAAA, 7,          static_cast<uint32_t>(-7)};
    std::mt19937 rng(20261220);  // 固定種子：失敗時可以重現
    for (int k = 0; k < 64; ++k) vals.push_back(static_cast<uint32_t>(rng()));

    struct Op {
        uint32_t (*enc)(uint32_t, uint32_t, uint32_t);
        uint32_t (*ref)(uint32_t, uint32_t);
        const char* name;
    };
    const std::array<Op, 8> ops = {{{enc::mul, ref_mul, "mul"},
                                    {enc::mulh, ref_mulh, "mulh"},
                                    {enc::mulhsu, ref_mulhsu, "mulhsu"},
                                    {enc::mulhu, ref_mulhu, "mulhu"},
                                    {enc::div, ref_div, "div"},
                                    {enc::divu, ref_divu, "divu"},
                                    {enc::rem, ref_rem, "rem"},
                                    {enc::remu, ref_remu, "remu"}}};
    int bad = 0;
    for (const Op& op : ops)
        for (uint32_t a : vals)
            for (uint32_t b : vals) {
                const uint32_t got = run(op.enc(t2, t0, t1), a, b), want = op.ref(a, b);
                if (got != want && ++bad <= 10)
                    ADD_FAILURE() << op.name << std::hex << " 0x" << a << ", 0x" << b << "：得到 0x"
                                  << got << "，應為 0x" << want;
            }
    EXPECT_EQ(bad, 0) << "共 " << ops.size() * vals.size() * vals.size() << " 組";
}

// ---- 5. 掃描程式能跑完（它的結果由回歸裡和 Spike 的逐指令比對檢查） -----------------
TEST(MulDivProgram, SweepRunsToTohost) {
    bitexact::System sys;
    sys.load(bitexact::load_elf_file(std::string(BITEXACT_ASM_DIR) + "/muldiv_sweep.elf"));
    const bitexact::RunResult r = sys.run(100000);
    EXPECT_EQ(r.outcome, bitexact::RunResult::Outcome::Passed);
    EXPECT_FALSE(r.first_trap.has_value());  // 乘除法沒有任何一條例外
    // 兩條載入 + 8 條乘除法 + 兩條迴圈控制，共 18 × 18 組；再加開頭 2 條（la 各 2 條）與結尾 4 條。
    EXPECT_EQ(r.steps, 4u + 18u * 18u * 12u + 4u);
}

}  // namespace
