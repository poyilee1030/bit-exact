// rtl/skew_delay.sv：標準答案是規格 4.1 的一句話「第 r 列晚 r 個週期」，用一份輸入的歷史紀錄直接查。
#include <gtest/gtest.h>

#include <Vskew_delay.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <vector>

#include "dut.h"

namespace {
using bitexact::rtl_test::ClockedDut;
using bitexact::rtl_test::from_bits;
using bitexact::rtl_test::to_bits;

constexpr unsigned kN = 8;  // 和 rtl/npu_pkg.sv 的 ARRAY_N、XOFF_W 相同
constexpr unsigned kW = 9;
using Row = std::array<int32_t, kN>;

class SkewDelay : public ::testing::Test {
  protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        dut_ = std::make_unique<ClockedDut<Vskew_delay>>(std::string("skew_delay_") + info->name());
        reset();
    }
    void reset() {
        (*dut_)->rst_n = 0;
        cycle(Row{});
        (*dut_)->rst_n = 1;
    }
    // 走一個週期：給 8 列輸入，回傳「這個週期」（上升緣之前）的 8 列輸出。
    Row cycle(const Row& in) {
        for (unsigned r = 0; r < kN; ++r) (*dut_)->d[r] = static_cast<uint16_t>(to_bits<kW>(in[r]));
        dut_->settle();
        Row out{};
        for (unsigned r = 0; r < kN; ++r) out[r] = from_bits<kW>((*dut_)->q[r]);
        dut_->tick();
        return out;
    }
    // 每個週期、每一列：q[r] 要等於 r 個週期之前的 d[r]；還沒有那麼早的輸入時是重置值 0。
    void expect_skewed(const std::vector<Row>& inputs) {
        for (size_t t = 0; t < inputs.size(); ++t) {
            const Row out = cycle(inputs[t]);
            for (unsigned r = 0; r < kN; ++r) {
                const int32_t want = t >= r ? inputs[t - r][r] : 0;
                ASSERT_EQ(out[r], want) << explain(inputs, t, r, out[r]);
            }
        }
    }
    // 失敗時直接說出「實際晚了幾個週期」：在這一列的歷史裡找出現在這個值是哪個週期送進去的。
    static std::string explain(const std::vector<Row>& in, size_t t, unsigned r, int32_t got) {
        const std::string where = "週期 " + std::to_string(t) + "、第 " + std::to_string(r) + " 列：";
        for (size_t k = 0; k <= t; ++k) {
            if (in[t - k][r] != got) continue;
            const std::string want = where + "應該晚 " + std::to_string(r) + " 個週期，";
            if (k < r) return want + "實際只晚 " + std::to_string(k) + " 個（早了 " + std::to_string(r - k) + " 個）";
            return want + "實際晚了 " + std::to_string(k) + " 個（多晚了 " + std::to_string(k - r) + " 個）";
        }
        return where + "這個值從來沒有送進來過";
    }
    std::unique_ptr<ClockedDut<Vskew_delay>> dut_;
};

// 每個週期、每一列的輸入都不一樣：少一個、重複一個、晚錯一個都看得出來。
TEST_F(SkewDelay, RowRIsRCyclesLate) {
    std::vector<Row> in(20);
    for (size_t t = 0; t < in.size(); ++t)
        for (unsigned r = 0; r < kN; ++r) in[t][r] = static_cast<int32_t>(t * 10 + r) + 1;
    expect_skewed(in);
}

// 9 位元有號數的兩端：符號與寬度在延遲線裡不能掉。
TEST_F(SkewDelay, KeepsSignAndWidth) {
    std::vector<Row> in(24, Row{});
    for (unsigned r = 0; r < kN; ++r) {
        in[0][r] = -255;
        in[1][r] = 255;
        in[2][r] = -256;
        in[3][r] = -1;
    }
    expect_skewed(in);
}

TEST_F(SkewDelay, RandomStream) {
    std::mt19937 rng(20);
    std::vector<Row> in(2000);
    for (Row& row : in)
        for (int32_t& v : row) v = static_cast<int32_t>(rng() % 511) - 255;
    expect_skewed(in);
}

// 重置之後，延遲線裡不能留著之前的資料。
TEST_F(SkewDelay, ResetClearsEveryStage) {
    Row ones;
    ones.fill(77);
    for (int i = 0; i < 12; ++i) cycle(ones);
    reset();
    for (int i = 0; i < 12; ++i)
        for (const int32_t v : cycle(Row{})) ASSERT_EQ(v, 0) << "重置後第 " << i << " 個週期";
}
// 下面兩個測的是測試工具本身：失敗訊息要分得出早與晚；要求錄波形時，目錄不存在也要錄得到。
TEST_F(SkewDelay, MessageTellsEarlyFromLate) {
    const std::vector<Row> in = {Row{0, 0, 10}, Row{0, 0, 20}, Row{0, 0, 30}, Row{0, 0, 40}};
    EXPECT_EQ(explain(in, 3, 2, 30), "週期 3、第 2 列：應該晚 2 個週期，實際只晚 1 個（早了 1 個）");
    EXPECT_EQ(explain(in, 3, 2, 10), "週期 3、第 2 列：應該晚 2 個週期，實際晚了 3 個（多晚了 1 個）");
}
TEST(ClockedDutWaves, CreatesTheDirectory) {
    const char* old = std::getenv("BITEXACT_WAVES");
    const std::string saved = old ? old : "";
    const std::filesystem::path root = std::filesystem::path(::testing::TempDir()) / "bitexact_waves_test";
    std::filesystem::remove_all(root);
    setenv("BITEXACT_WAVES", (root / "new").c_str(), 1);
    { ClockedDut<Vskew_delay>("probe").tick(); }
    old ? setenv("BITEXACT_WAVES", saved.c_str(), 1) : unsetenv("BITEXACT_WAVES");
    EXPECT_TRUE(std::filesystem::exists(root / "new" / "probe.fst"));
    std::filesystem::remove_all(root);
}
}  // namespace
