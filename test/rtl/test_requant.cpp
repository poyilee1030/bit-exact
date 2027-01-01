// rtl/requant.sv：標準答案是 C++ 功能模型的 requantize（Step 11，已經和 NumPy 在 10 萬組上對過）。
//
// 不同時印出第一組不同的輸入，和每一段的中間值（RTL／模型）：第一個不同的段就是出錯的地方。
#include <gtest/gtest.h>

#include <Vrequant.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "bitexact/npu/quant.h"
#include "dut.h"

namespace {
namespace npu = bitexact::npu;
using bitexact::rtl_test::from_bits;
using bitexact::rtl_test::to_bits;

constexpr int32_t kMin = std::numeric_limits<int32_t>::min(), kMax = std::numeric_limits<int32_t>::max();
constexpr int32_t kHalf = 1 << 30;  // 定點乘數 0.5

struct Input {
    int32_t acc, mult;
    int shift, zp, act_min = -128, act_max = 127;
};
struct Stages {  // 規格第 3 節的四段：左移夾值、SRDHM、RDBPOT（= MBQM）、加 zero point 再夾值
    int32_t shifted, high, scaled, result;
    bool operator==(const Stages&) const = default;
};

Stages model(const Input& in) {
    const int left = std::max(in.shift, 0), right = std::max(-in.shift, 0);
    Stages s{};
    s.shifted = static_cast<int32_t>(std::clamp<int64_t>(int64_t{in.acc} * (int64_t{1} << left), kMin, kMax));
    s.high = npu::saturating_rounding_doubling_high_mul(s.shifted, in.mult);
    s.scaled = npu::rounding_divide_by_pot(s.high, right);
    s.result = npu::requantize(in.acc, in.mult, in.shift, in.zp, in.act_min, in.act_max);
    return s;
}

class Requant : public ::testing::Test {
  protected:
    void drive(const Input& in) {
        dut_.acc = to_bits<32>(in.acc);
        dut_.mult = to_bits<32>(in.mult);
        dut_.shift = static_cast<uint8_t>(to_bits<6>(in.shift));
        dut_.zp = static_cast<uint8_t>(to_bits<8>(in.zp));
        dut_.act_min = static_cast<uint8_t>(to_bits<8>(in.act_min));
        dut_.act_max = static_cast<uint8_t>(to_bits<8>(in.act_max));
    }
    void tick() {  // 上升緣：四排正反器都換上新值
        dut_.clk = 0;
        dut_.eval();
        dut_.clk = 1;
        dut_.eval();
    }
    // 給一組輸入，按著不動 4 個週期：管線走完，四段的值都是這一組的。
    Stages rtl(const Input& in) {
        drive(in);
        for (int i = 0; i < 4; ++i) tick();
        return {from_bits<32>(dut_.shifted), from_bits<32>(dut_.high), from_bits<32>(dut_.scaled),
                from_bits<8>(dut_.result)};
    }
    // 比一組：相同就回傳 true；不同就記一筆，只有第一筆印出細節（突變時常常錯幾萬筆）。
    bool check(const Input& in) {
        const Stages got = rtl(in), want = model(in);
        ++total_;
        if (got == want) return true;
        if (++mismatches_ == 1) {
            const char* where = got.shifted != want.shifted ? "左移夾值" : got.high != want.high ? "SRDHM"
                                : got.scaled != want.scaled ? "RDBPOT" : "加 zero point 與夾值";
            ADD_FAILURE() << "第一個不同：再量化錯在「" << where << "」，acc=" << in.acc << " m=" << in.mult
                          << " shift=" << in.shift << " zp=" << in.zp << " act=[" << in.act_min << ", " << in.act_max
                          << "]\n  左移夾值：RTL " << got.shifted << "，模型 " << want.shifted
                          << "\n  SRDHM：  RTL " << got.high << "，模型 " << want.high
                          << "\n  RDBPOT： RTL " << got.scaled << "，模型 " << want.scaled
                          << "\n  結果：   RTL " << got.result << "，模型 " << want.result;
        }
        return false;
    }
    void TearDown() override {
        EXPECT_EQ(mismatches_, 0u) << "共 " << mismatches_ << " 組不同（" << total_ << " 組中）";
    }
    Vrequant dut_;
    uint64_t total_ = 0, mismatches_ = 0;
};

// quant-spec 3.1、3.2 的手算例子：.5 的規則兩段不同（SRDHM 往 +∞、RDBPOT 遠離 0）。
TEST_F(Requant, HandExamplesStageByStage) {
    const auto high = [&](int32_t acc) { return rtl({acc, kHalf, 0, 0}).high; };
    EXPECT_EQ(high(3), 2);    // 1.5
    EXPECT_EQ(high(-3), -1);  // -1.5
    EXPECT_EQ(high(-1), 0);   // -0.5
    const auto rdbpot = [&](int32_t x) { return rtl({2 * x, kHalf, -1, 0}).scaled; };  // 2x × 0.5 = x，再 ÷ 2
    EXPECT_EQ(rdbpot(5), 3);    // 2.5
    EXPECT_EQ(rdbpot(-5), -3);  // -2.5
    EXPECT_EQ(rtl({5, kHalf, -1, 10}).result, 12);
}

// 管線：每個週期給一個新的累加值，第 4 個週期之後一個一個出來，順序不變、一個都不少。中間那一排（shifted）只晚 1 個週期。
TEST_F(Requant, OneNewValueEveryCycle) {
    std::mt19937_64 rng(56);
    std::vector<Input> in;
    for (int i = 0; i < 1000; ++i) in.push_back({static_cast<int32_t>(rng()) >> (rng() % 24), 1518500250, -7, 3});
    for (size_t t = 0; t < in.size() + 4; ++t) {
        drive(in[std::min(t, in.size() - 1)]);
        dut_.eval();
        if (t >= 1 && t <= in.size()) {
            ASSERT_EQ(from_bits<32>(dut_.shifted), model(in[t - 1]).shifted) << "週期 " << t;
        }
        if (t >= 3 && t < in.size() + 3) {
            ASSERT_EQ(from_bits<32>(dut_.high), model(in[t - 3]).high) << "週期 " << t;
        }
        if (t >= 4) {
            ASSERT_EQ(from_bits<32>(dut_.scaled), model(in[t - 4]).scaled) << "週期 " << t;
            ASSERT_EQ(from_bits<8>(dut_.result), model(in[t - 4]).result) << "週期 " << t << "，第 " << t - 4 << " 個值";
        }
        tick();
    }
}

// 每一段的極端值兩兩組合：飽和（−2^31 × −2^31）、左移溢位、最大的右移、加 zero point 之後超出 int32。
TEST_F(Requant, Corners) {
    const int32_t values[] = {kMin, kMin + 1, -kHalf - 1, -kHalf, -5, -3, -1, 0, 1, 3, 5, kHalf, kHalf + 1, kMax - 1, kMax};
    for (const int32_t acc : values)
        for (const int32_t mult : values)
            for (const int shift : {-31, -30, -1, 0, 1, 29, 30})
                for (const int zp : {-128, 0, 127}) check({acc, mult, shift, zp});
}

// 入庫的 10 萬組：同時比 C++ 模型與檔案裡 NumPy 的答案。
TEST_F(Requant, CommittedVectors) {
    std::ifstream f(std::string(BITEXACT_VECTOR_DIR) + "/requant.bin", std::ios::binary);
    const std::vector<unsigned char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    ASSERT_EQ(d.size(), 1500016u) << "test/vectors/requant.bin 讀不到或大小不對";
    for (size_t at = 16; at < d.size(); at += 15) {
        int32_t acc = 0, mult = 0, mbqm = 0;
        int8_t tail[2], want = 0;
        std::memcpy(&acc, &d[at], 4);
        std::memcpy(&mult, &d[at + 4], 4);
        std::memcpy(tail, &d[at + 8], 2);
        std::memcpy(&mbqm, &d[at + 10], 4);
        std::memcpy(&want, &d[at + 14], 1);
        const Input in{acc, mult, tail[0], tail[1]};
        if (!check(in)) continue;
        const Stages got = rtl(in);
        ASSERT_EQ(got.scaled, mbqm) << "第 " << (at - 16) / 15 << " 筆：和 NumPy 的 MBQM 不同";
        ASSERT_EQ(got.result, want) << "第 " << (at - 16) / 15 << " 筆：和 NumPy 的結果不同";
    }
    EXPECT_EQ(total_, 100000u);
}

// 100 萬組隨機：大小各種都有（隨機位移），活化範圍也隨機。
TEST_F(Requant, RandomMillion) {
    std::mt19937_64 rng(21);
    const auto int32 = [&] { return static_cast<int32_t>(static_cast<int64_t>(rng()) >> (32 + rng() % 32)); };
    const auto int8 = [&] { return static_cast<int>(rng() % 256) - 128; };
    for (int i = 0; i < 1'000'000; ++i) {
        // 一半用實際會出現的乘數（[2^30, 2^31)，quantize_multiplier 的範圍），一半什麼都可以。
        const int32_t mult = i % 2 ? static_cast<int32_t>(kHalf + rng() % (1u << 30)) : int32();
        int lo = int8(), hi = int8();
        if (lo > hi) std::swap(lo, hi);
        check({int32(), mult, static_cast<int>(rng() % 62) - 31, int8(), lo, hi});
    }
}
}  // namespace
