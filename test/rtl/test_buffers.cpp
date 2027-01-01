// rtl/lane_buffer.sv、line_buffer.sv、read_ahead.sv：用 SRAM 搭的緩衝區，讀寫的結果和一個 std::vector 相同，只是晚一個週期。
// rtl/sram_1rw1r.sv 在沒有保證的時候給垃圾值，所以排錯了埠或早晚差一個週期，這裡就會不同。
#include <gtest/gtest.h>

#include <Vlane_buffer.h>
#include <Vline_buffer.h>
#include <Vline_buffer_wbuf.h>
#include <Vread_ahead.h>

#include <cstdint>
#include <deque>
#include <random>
#include <string>
#include <vector>

#include "dut.h"

namespace {
using bitexact::rtl_test::ClockedDut;
constexpr uint32_t kBytes = 8192;

class Rng {
  public:
    explicit Rng(uint64_t seed) : rng_(seed) {}
    uint32_t below(uint32_t n) { return static_cast<uint32_t>(rng_() % n); }
    uint8_t byte() { return static_cast<uint8_t>(rng_()); }

  private:
    std::mt19937_64 rng_;
};

// 寫 n 個相鄰的位元組，有的不寫；超過結尾就繞回開頭，和 13 位元的位址一樣。
template <class Dut>
void write(Dut& d, std::vector<uint8_t>& mem, Rng& rng, uint32_t at, size_t n) {
    d.wr_addr = static_cast<uint16_t>(at);
    for (size_t i = 0; i < n; ++i) {
        d.we[i] = rng.below(4) != 0;
        d.wr_data[i] = rng.byte();
        if (d.we[i]) mem[(at + i) % kBytes] = d.wr_data[i];
    }
}
template <class Dut>
void stop_writing(Dut& d, size_t n) {
    for (size_t i = 0; i < n; ++i) d.we[i] = 0;
}

// IBUF：8 個位址互不相干，落在同一塊、同一列也一樣。
TEST(Buffers, EightUnrelatedReads) {
    ClockedDut<Vlane_buffer> dut("lane_buffer");
    Rng rng(58);
    std::vector<uint8_t> mem(kBytes);
    for (uint32_t at = 0; at < kBytes; at += 8) {
        dut->wr_addr = static_cast<uint16_t>(at);
        for (size_t i = 0; i < 8; ++i) {
            dut->we[i] = 1;
            mem[at + i] = dut->wr_data[i] = rng.byte();
        }
        dut.tick();
    }
    for (int t = 0; t < 4000; ++t) {
        if (rng.below(4) == 0) {  // 插一筆寫
            write(*dut, mem, rng, rng.below(kBytes / 8) * 8, 8);
            dut.tick();
        }
        stop_writing(*dut, 8);
        uint32_t at[8];
        const uint32_t near = rng.below(kBytes);
        for (size_t r = 0; r < 8; ++r) {
            at[r] = t % 3 == 0 ? near : t % 3 == 1 ? (near + static_cast<uint32_t>(r) * 64) % kBytes : rng.below(kBytes);
            dut->rd_addr[r] = static_cast<uint16_t>(at[r]);
        }
        dut.tick();
        for (size_t r = 0; r < 8; ++r) dut->rd_addr[r] = static_cast<uint16_t>(rng.below(kBytes));  // 位址已經換掉了，值還是上一個的
        dut.settle();
        for (size_t r = 0; r < 8; ++r)
            ASSERT_EQ(dut->rd_data[r], mem[at[r]]) << "第一個不同：第 " << t << " 次、第 " << r << " 列、位址 " << at[r];
    }
}

// WBUF、OBUF：從任何位址開始的一段；寫和埠 1 的讀同時進行，只要不碰同一列。
template <class Model>
void any_alignment(const std::string& name, size_t rd0) {
    ClockedDut<Model> dut(name);
    Rng rng(59);
    std::vector<uint8_t> mem(kBytes);
    for (uint32_t at = 0; at < kBytes; at += 8) {
        dut->wr_addr = static_cast<uint16_t>(at);
        for (size_t i = 0; i < 8; ++i) {
            dut->we[i] = 1;
            mem[at + i] = dut->wr_data[i] = rng.byte();
        }
        dut.tick();
    }
    for (int t = 0; t < 8000; ++t) {
        const uint32_t at1 = t < 64 ? static_cast<uint32_t>(t) : rng.below(kBytes), at0 = rng.below(kBytes / 4) * 4;
        const bool read0 = rd0 > 1 && rng.below(2) == 0;
        std::vector<uint8_t> want1, want0;
        for (uint32_t i = 0; i < 8; ++i) want1.push_back(mem[(at1 + i) % kBytes]);
        for (uint32_t i = 0; i < rd0; ++i) want0.push_back(mem[(at0 + i) % kBytes]);
        dut->rd1_en = 1;
        dut->rd1_addr = static_cast<uint16_t>(at1);
        dut->rd0_en = read0;
        dut->rd0_addr = static_cast<uint16_t>(at0);
        stop_writing(*dut, 8);
        if (!read0) write(*dut, mem, rng, (at1 + 32 + rng.below(kBytes - 64)) % kBytes, 8);
        dut.tick();
        dut->rd1_en = dut->rd0_en = 0;
        dut->rd1_addr = static_cast<uint16_t>(rng.below(kBytes));
        dut->rd0_addr = static_cast<uint16_t>(rng.below(kBytes));
        dut.settle();
        for (size_t i = 0; i < 8; ++i) ASSERT_EQ(dut->rd1_data[i], want1[i]) << "第一個不同：第 " << t << " 次、埠 1、位址 " << at1 << " + " << i;
        for (size_t i = 0; read0 && i < rd0; ++i) ASSERT_EQ(dut->rd0_data[i], want0[i]) << "第一個不同：第 " << t << " 次、埠 0、位址 " << at0 << " + " << i;
    }
}
TEST(Buffers, OutputBufferAnyAlignment) { any_alignment<Vline_buffer>("line_buffer_obuf", 1); }
TEST(Buffers, WeightBufferAnyAlignment) { any_alignment<Vline_buffer_wbuf>("line_buffer_wbuf", 12); }

// 先讀好：外部記憶體要停就停，收走的每一筆都照順序、不漏不重複；一直收的時候中間不斷。
TEST(Buffers, ReadAheadNeverStalls) {
    ClockedDut<Vread_ahead> dut("read_ahead");
    Rng rng(60);
    dut->run = dut->pop = 0;
    dut->rst_n = 0;
    dut.tick();
    dut->rst_n = 1;
    for (uint32_t round = 0; round < 300; ++round) {
        const uint32_t beats = 1 + rng.below(40), pause = round % 3;  // pause = 0：每個週期都收
        uint32_t taken = 0, coming = kBytes;
        for (uint32_t t = 0; taken < beats; ++t) {
            ASSERT_LT(t, 1000u) << "第 " << round << " 輪卡住了";
            dut->run = 1;
            for (size_t i = 0; i < 8; ++i) dut->rd_data[i] = coming == kBytes ? 0xEE : static_cast<uint8_t>(coming / 8 * 31 + i);
            dut.settle();
            if (pause == 0) {
                ASSERT_EQ(dut->valid, t >= 2) << "第一筆等 2 個週期，之後每個週期都要有：第 " << t << " 個週期";
            }
            dut->pop = dut->valid && (pause == 0 || rng.below(pause + 1) == 0);
            dut.settle();
            if (dut->pop) {
                for (size_t i = 0; i < 8; ++i)
                    ASSERT_EQ(dut->data[i], static_cast<uint8_t>(taken * 31 + i)) << "第一個不同：第 " << round << " 輪、第 " << taken << " 筆";
                ++taken;
            }
            coming = dut->rd_en ? dut->rd_addr : kBytes;
            dut.tick();
        }
        dut->run = dut->pop = 0;
        dut.tick();
    }
}
}  // namespace
