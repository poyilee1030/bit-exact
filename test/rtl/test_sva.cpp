// 斷言本身的測試（rtl/sva/）：直接撥檢查模組的輸入。照規矩走一遍，一條都不能叫；故意違規一次，剛好那一條要叫。
//
// 沒有這一份，「斷言從來沒叫過」有兩種可能：設計是對的，或斷言寫錯了、永遠不會叫。
#include <Vdma_sva.h>
#include <Vgemm_ctrl_sva.h>
#include <Vgemm_sva.h>
#include <Vnpu_core_sva.h>
#include <Vsram_sva.h>
#include <gtest/gtest.h>

#include <functional>
#include <string>
#include <vector>

#include "dut.h"

namespace {
using bitexact::rtl_test::ClockedDut;

// 重置兩個週期，再走 cycles 個週期；每個週期由 drive(t) 決定輸入。回傳斷言叫了幾次、說了什麼（Verilator 印在 stdout）。
struct Heard {
    int errors;
    std::string text;
    bool only(const std::string& name) const {  // 每一次都是這一條
        size_t n = 0;
        for (size_t at = 0; (at = text.find("Assertion failed", at)) != std::string::npos; ++at) ++n;
        size_t mine = 0;
        for (size_t at = 0; (at = text.find("." + name + ":", at)) != std::string::npos; ++at) ++mine;
        return n > 0 && n == mine;
    }
};
template <class Model>
Heard run(int cycles, const std::function<void(Model&, int)>& drive) {
    testing::internal::CaptureStdout();
    int errors = 0;
    {
        ClockedDut<Model> dut("sva");
        dut.expect_errors = true;
        if constexpr (requires { dut->rst_n; }) dut->rst_n = 0;  // SRAM 沒有重置
        drive(*dut, 0);
        dut.tick();
        dut.tick();
        if constexpr (requires { dut->rst_n; }) dut->rst_n = 1;
        for (int t = 0; t < cycles; ++t) {
            drive(*dut, t);
            dut.tick();
        }
        errors = dut.errors();
    }
    return {errors, testing::internal::GetCapturedStdout()};
}

// 一個違規：在合法的走法上改掉一點點（break_it 在 drive 之後呼叫），應該叫的斷言是 name。
template <class Model>
struct Violation {
    const char* name;
    std::function<void(Model&, int)> break_it;
};
template <class Model>
void check(int cycles, const std::function<void(Model&, int)>& legal, const std::vector<Violation<Model>>& violations) {
    const Heard quiet = run<Model>(cycles, legal);
    EXPECT_EQ(quiet.errors, 0) << "照規矩走，斷言卻叫了：\n" << quiet.text;
    for (const auto& v : violations) {
        const Heard h = run<Model>(cycles, [&](Model& d, int t) {
            legal(d, t);
            v.break_it(d, t);
        });
        EXPECT_GT(h.errors, 0) << v.name << " 沒有叫";
        EXPECT_TRUE(h.errors == 0 || h.only(v.name)) << "應該只有 " << v.name << " 叫：\n" << h.text;
    }
}

// ---- SRAM：一個埠寫第 3 列，另一個埠讀別列。 ----
TEST(Sva, Sram) {
    using D = Vsram_sva;
    const auto legal = [](D& d, int t) {
        d.csb0 = d.web0 = 0;
        d.csb1 = t == 4;
        d.addr0 = 3;
        d.addr1 = t == 4 ? 3 : 4;  // 沒有選到的時候，位址一樣也沒關係
    };
    check<D>(6, legal, {{"no_read_while_writing", [](D& d, int t) { if (t == 2) d.addr1 = 3; }}});
}

// ---- dma：讀 20 個位元組。第 1 個週期起要求，等 3 個週期，3 筆。 ----
void dma_legal(Vdma_sva& d, int t) {
    const bool req = t >= 1 && t <= 6, ack = t >= 4 && t <= 6;
    d.write = d.mem_write = 0;
    d.mem_req = req;
    d.mem_ack = ack;
    d.last_beat = t == 6;
    d.mem_addr = 0x100 + (t > 4 && req ? static_cast<uint32_t>(t - 4) * 8 : 0);
    d.mem_bytes = 20;
    for (size_t i = 0; i < 8; ++i) d.buf_we[i] = ack && (t < 6 || i < 4);
}
TEST(Sva, Dma) {
    using D = Vdma_sva;
    check<D>(9, dma_legal,
             {{"hold_until_ack", [](D& d, int t) { if (t == 2) d.mem_addr += 8; }},
              {"hold_until_ack", [](D& d, int t) { if (t == 3) d.mem_bytes = 21; }},
              {"next_beat", [](D& d, int t) { if (t >= 5) d.mem_addr -= 8; }},
              {"next_beat", [](D& d, int t) { if (t == 6) d.mem_bytes = 21; }},
              {"ack_needs_req", [](D& d, int t) { if (t == 8) d.mem_ack = 1; }},
              {"write_buffer_only_on_ack", [](D& d, int t) { if (t == 2) d.buf_we[3] = 1; }},
              {"write_buffer_only_on_ack", [](D& d, int) { d.write = 1; }}});
}

// ---- gemm_ctrl：N = 8、P = 3、一塊。載入 8、送 3、排空 14、再量化 3、等管線 6。 ----
void ctrl_legal(Vgemm_ctrl_sva& d, int t) {
    const int at = t - 2;  // start 在 t = 1
    d.dim_p = at < 34 ? 3 : 5;  // 做完的下一個週期，外面可以換成下一次的 P
    d.start = t == 1;
    d.loading = at >= 0 && at < 8;
    d.streaming = at >= 8 && at < 11;
    d.lead = at >= 7 && at < 10;  // 比 streaming 早一個週期
    d.requant = at >= 25 && at < 28;
    d.cnt = static_cast<uint16_t>(at < 0 ? 0 : at < 8 ? at : at < 11 ? at - 8 : at < 25 ? at - 11 : at < 28 ? at - 25 : at < 34 ? at - 28 : 0);
    d.done = at == 33;
    d.ready = at < 0 || at >= 33;
}
TEST(Sva, GemmCtrl) {
    using D = Vgemm_ctrl_sva;
    const auto shift = [](D& d, int t, int from, int by) {  // 從 from 起，時間表整個移 by 個週期
        if (t >= from) ctrl_legal(d, t + by);
    };
    check<D>(39, ctrl_legal,
             {{"start_loads", [](D& d, int t) { if (t == 37 || t == 38) d.start = d.ready = 1; }},
              {"load_n_cycles", [&](D& d, int t) { shift(d, t, 9, 1); d.lead |= t == 8; }},              // 只載入 7 個週期
              {"stream_p_cycles", [&](D& d, int t) { shift(d, t, 12, 1); d.lead &= t != 11; }},            // 只送 2 個
              {"stream_not_longer", [&](D& d, int t) { shift(d, t, 13, -1); d.lead |= t == 12; }},         // 最後一個送了兩次
              {"requant_not_longer", [&](D& d, int t) { shift(d, t, 30, -1); }},        // 最後一個位置送了兩次
              {"flush_cycles", [&](D& d, int t) { shift(d, t, 32, -1); d.done = 0; d.ready = t < 2 || t >= 37; }},   // 多等 1 個
              {"flush_cycles", [](D& d, int t) { if (t >= 35) d.loading = 1; d.done = 0; }},  // 管線還沒走完就載入下一塊
              {"drain_cycles", [&](D& d, int t) { shift(d, t, 20, 1); }},               // 排空少 1 個
              {"drain_cycles", [&](D& d, int t) { shift(d, t, 20, -1); }},              // 排空多 1 個
              {"requant_p_cycles", [&](D& d, int t) { shift(d, t, 28, 2); d.done = 0; }},  // 只送 1 個位置
              {"one_thing_at_a_time", [](D& d, int t) { if (t == 38) d.loading = d.requant = 1; }},
              {"done_is_last_write", [](D& d, int t) { if (t == 34) d.done = 1; }},
              {"lead_then_stream", [](D& d, int t) { if (t == 20) d.lead = 1; }},          // 讀了卻沒有送
              {"stream_after_lead", [](D& d, int t) { if (t == 10) d.lead = 0; }}});
}

// ---- gemm：K = 10、M = 11，第二塊（k_base = m_base = 8）：列 0–1、行 0–2 有效。 ----
void gemm_legal(Vgemm_sva& d, int t) {
    d.dim_k = 10;
    d.dim_m = 11;
    d.k_base = d.m_base = 8;
    d.loading = t >= 1 && t < 9;
    d.load_column = 0;
    d.load_at = static_cast<uint8_t>(t >= 1 && t < 9 ? t - 1 : 0);
    d.streaming = t >= 9 && t < 12;
    d.requant = t >= 26 && t < 29;
    for (size_t i = 0; i < 8; ++i) {
        d.load_w[i] = i < 3 && d.load_at < 2 ? 7 : 0;
        d.in_x[i] = i < 2 ? 5 : 0;
        d.psum_valid[i] = t >= 15 && t < 25;
        d.acc_valid[i] = t >= 28 && t < 31 && i < 3;  // 讀累加器 2 個週期，再量化 4 個
        d.out_valid[i] = t >= 32 && t < 35 && i < 3;
    }
}
TEST(Sva, Gemm) {
    using D = Vgemm_sva;
    check<D>(37, gemm_legal,
             {{"base_in_range", [](D& d, int t) { if (t == 26) d.k_base = 16; }},
              {"column_beyond_m_not_written", [](D& d, int t) { if (t == 29) d.acc_valid[3] = 1; if (t == 33) d.out_valid[3] = 1; }},
              {"column_beyond_m_not_written", [](D& d, int t) { if (t == 24) d.acc_valid[0] = 1; if (t == 28) d.out_valid[0] = 1; }},
              {"valid_travels_with_data", [](D& d, int t) { if (t == 33) d.out_valid[1] = 0; }},
              {"nothing_else_is_written", [](D& d, int t) { if (t == 35) d.out_valid[2] = 1; }},
              {"column_beyond_m_is_zero", [](D& d, int t) { if (t == 2) d.load_w[3] = 0xFF; }},
              {"column_beyond_m_is_zero", [](D& d, int t) { if (t == 5) d.load_column = 1, d.load_at = 3, d.load_w[0] = 7; }},  // 一次一行：第 3 行整行要是 0
              {"weight_beyond_k_is_zero", [](D& d, int t) { if (t == 5) d.load_at = 2, d.load_w[0] = 7; }},
              {"row_beyond_k_is_zero", [](D& d, int t) { if (t == 10) d.in_x[7] = 1; }},
              {"accumulate_before_requant", [](D& d, int t) { if (t == 26) d.psum_valid[7] = 1; }}});
}

// ---- npu_core：每段各幾個週期。 ----
void core_legal(Vnpu_core_sva& d, int t) {
    const int length[] = {2, 4, 3, 2, 5, 2, 3};  // 閒、啟動、層紀錄、輸入、計算、輸出、閒
    int stage = 0, at = t;
    while (stage < 6 && at >= length[stage]) at -= length[stage++];
    d.stage = static_cast<uint8_t>(stage % 6);
    d.start = t == 1;
    d.ready = d.stage == 0;
    d.done = d.stage == 5 && at == 1;
    d.mem_req = d.stage == 2 || d.stage == 3 || d.stage == 5;
    d.mem_write = d.stage == 5;
    d.mem_ack = d.mem_req;
    d.mem_wvalid = d.mem_write;
    d.dma_addr = 8;
    for (size_t i = 0; i < 8; ++i) d.ibuf_we[i] = d.stage == 3;
    d.refused = 0;
    d.window_base = 0x100;  // 三段都從 0x100 起、一筆 8 個位元組：剛好貼齊視窗
    d.window_limit = 0x107;
    d.seg_addr = d.mem_addr = 0x100;
    for (size_t i = 0; i < 8; ++i) d.mem_strb[i] = d.mem_req;
    d.cfg = 1;
    for (size_t i = 0; i < 8; ++i) d.obuf_we[i] = d.stage == 4 && at > 2;
}
TEST(Sva, NpuCore) {
    using D = Vnpu_core_sva;
    const auto skip = [](D& d, int t, int from) { if (t >= from) core_legal(d, t + 1); };
    check<D>(20, core_legal,
             {{"start_makes_busy", [](D& d, int t) { if (t == 20 - 2) d.start = 1; if (t == 19) d.cfg = 1; }},
              {"done_one_cycle", [](D& d, int t) { if (t == 16) d.done = 1; }},
              {"done_when_busy", [](D& d, int t) { if (t == 13) d.done = 1; if (t == 14) { d.ready = 1; } }},
              {"start_takes_4", [&](D& d, int t) { skip(d, t, 4); }},
              {"stages_in_order", [](D& d, int t) { if (t == 9 || t == 10) { d.stage = 4; d.mem_req = 0; } }},
              {"dma_only_in_its_stages", [](D& d, int t) { if (t == 12) d.mem_req = 1; }},
              {"dma_only_in_its_stages", [](D& d, int t) { if (t == 7) d.mem_req = 0; }},
              {"write_only_in_output", [](D& d, int t) { if (t == 7) d.mem_write = d.mem_wvalid = 1; }},
              {"byte_in_window", [](D& d, int t) { if (t == 7) d.window_base = 0x101; }},     // 第一個位元組在外面
              {"byte_in_window", [](D& d, int t) { if (t == 7) d.window_limit = 0x106; }},    // 最後一個在外面
              {"never_wraps", [](D& d, int t) { if (t == 7) d.window_base = 0, d.mem_addr = 0; }},  // 視窗裡，但是在起點前面
              {"config_is_stable", [](D& d, int t) { if (t >= 12) d.cfg = 0; }},
              {"config_is_stable", [](D& d, int t) { if (t == 1) d.cfg = 0; }},
              {"ack_needs_data", [](D& d, int t) { if (t == 16) d.mem_wvalid = 0; }},
              {"ibuf_written_aligned", [](D& d, int t) { if (t == 9) d.dma_addr = 12; }},
              {"obuf_only_in_compute", [](D& d, int t) { if (t == 6) d.obuf_we[5] = 1; }}});
    // 被 DMA 視窗擋下的一層：啟動 4 個週期就回到閒著。
    const auto refused = [](D& d, int t) {
        core_legal(d, t < 6 ? t : 0);
        d.refused = d.done = t == 5;
        d.window_base = 1, d.window_limit = 0;  // 什麼都不能碰，也真的沒有碰
    };
    check<D>(12, refused,
             {{"refused_is_done", [](D& d, int t) { if (t == 5) d.done = 0; }},
              {"start_takes_4", [&](D& d, int t) { if (t >= 4) refused(d, t + 1); }}});  // 才檢查 3 個週期就放棄
}
}  // namespace
