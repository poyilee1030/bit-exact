// rtl/dma_window.sv：標準答案是 64 位元的 C++，加法不會繞回 0。
#include <gtest/gtest.h>

#include <Vdma_window.h>

#include <algorithm>
#include <cstdint>
#include <random>

namespace {

class DmaWindow : public ::testing::Test {
  protected:
    bool ok(uint32_t base, uint32_t limit, uint32_t addr, uint32_t bytes) {
        dut_.base = base;
        dut_.limit = limit;
        dut_.addr = addr;
        dut_.bytes = bytes;
        dut_.eval();
        return dut_.ok;
    }
    void expect_like_cpp(uint32_t base, uint32_t limit, uint32_t addr, uint32_t bytes) {
        const bool want = addr >= base && uint64_t{addr} + bytes - 1 <= limit;
        ASSERT_EQ(ok(base, limit, addr, bytes), want) << std::hex << "base=" << base << " limit=" << limit << " addr=" << addr << " bytes=" << bytes;
        (want ? inside_ : outside_)++;
    }
    Vdma_window dut_;
    int inside_ = 0, outside_ = 0;
};

// 兩端各差一個位元組：剛好貼齊可以，伸出去一個就不行。
TEST_F(DmaWindow, OneByteAtEachEnd) {
    for (const uint32_t n : {1u, 2u, 8u, 220u, 8192u, 1u << 22}) {
        const uint32_t a = 0x80001003u;
        EXPECT_TRUE(ok(a, a + n - 1, a, n)) << n;
        EXPECT_FALSE(ok(a + 1, a + n - 1, a, n)) << n << "：頭在外面";
        EXPECT_FALSE(ok(a, a + n - 2, a, n)) << n << "：尾在外面";
        EXPECT_FALSE(ok(a + n, 0xFFFFFFFFu, a, n)) << n << "：整段在前面";
        EXPECT_FALSE(ok(0, a - 1, a, n)) << n << "：整段在後面";
    }
}

// 位址空間的兩端。
TEST_F(DmaWindow, EndsOfTheAddressSpace) {
    EXPECT_TRUE(ok(0, 0xFFFFFFFFu, 0, 1));
    EXPECT_TRUE(ok(0, 0xFFFFFFFFu, 0xFFFFFFFFu, 1)) << "最後一個位元組";
    EXPECT_TRUE(ok(0, 0xFFFFFFFFu, 0xFFFFFF00u, 256)) << "剛好到底";
    EXPECT_FALSE(ok(0, 0xFFFFFFFFu, 0xFFFFFF00u, 257)) << "繞回 0：全部打開也不行";
    EXPECT_FALSE(ok(0, 0xFFFFFFFFu, 0xFFFFFFFFu, 1u << 22));
    EXPECT_TRUE(ok(0, 0, 0, 1)) << "視窗只有一個位元組";
    EXPECT_FALSE(ok(0, 0, 0, 2));
    EXPECT_FALSE(ok(1, 0, 0, 1)) << "起點比終點大：什麼都不行";
    EXPECT_FALSE(ok(0xFFFFFFFFu, 0, 0xFFFFFFFFu, 1));
}

// 兩端都落在邊界附近的隨機值；兩種答案都要常常出現。
TEST_F(DmaWindow, RandomLikeCpp) {
    std::mt19937_64 rng(54);
    for (int i = 0; i < 200000; ++i) {
        const auto addr = static_cast<uint32_t>(rng());
        const uint32_t bytes = 1 + static_cast<uint32_t>(rng()) % (1u << (rng() % 23));
        const auto near = [&](uint32_t v) { return rng() % 8 ? v + static_cast<uint32_t>(rng() % 5) - 2 : static_cast<uint32_t>(rng()); };
        expect_like_cpp(near(addr), near(addr + bytes - 1), addr, bytes);
        if (HasFatalFailure()) return;
    }
    EXPECT_GT(inside_, 30000);
    EXPECT_GT(outside_, 30000);
}

}  // namespace
