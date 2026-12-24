// tlm/arbiter_tlm（Step 42）：docs/bus-spec.md 的每一條。
#include "arbiter_tlm.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "bitexact/ram.h"
#include "bus_port.h"
#include "bus_tlm.h"
#include "device_tlm.h"

namespace {
using bitexact::MemResult;
using bitexact::Ram;
using bitexact::tlm::ArbiterTlm;
using bitexact::tlm::BusPolicy;
using bitexact::tlm::BusPort;
using bitexact::tlm::BusTlm;
using bitexact::tlm::DeviceTlm;
using sc_core::sc_time;

const sc_time kPeriod(10, sc_core::SC_NS);

// 一筆：最早在第 earliest 個週期送出（上一筆還沒做完就等它做完）。
struct Ask {
    uint64_t earliest;
    uint32_t bytes;
};
struct Row {
    std::string name;
    uint64_t sent, last;  // 送出的週期、佔用的最後一個週期
    bool operator==(const Row&) const = default;
};
void PrintTo(const Row& r, std::ostream* os) { *os << r.name << "：" << r.sent << " 送出，做到 " << r.last; }

struct Bench : sc_core::sc_module {
    ArbiterTlm arb;
    Ram ram{64};
    BusTlm bus{"bus"};
    DeviceTlm dev{"dev", ram};
    BusPort core{"core"}, dma{"dma"};
    std::vector<Ask> core_asks, dma_asks;
    std::vector<Row> rows;  // 照做完的順序

    Bench(const sc_core::sc_module_name& name, BusPolicy policy, uint32_t width, std::vector<Ask> c, std::vector<Ask> d)
        : sc_core::sc_module(name), arb("arb", kPeriod, policy, width), core_asks(std::move(c)), dma_asks(std::move(d)) {
        core.socket.bind(arb.in);
        dma.socket.bind(arb.in);
        arb.out.bind(bus.in);
        bus.map(0, 64, dev.socket);
        SC_HAS_PROCESS(Bench);
        SC_THREAD(run_dma);  // 故意先建立 DMA 的：同一個週期送出的要求，結果不能看誰先執行
        SC_THREAD(run_core);
    }
    static uint64_t cycle() { return sc_core::sc_time_stamp().value() / kPeriod.value(); }
    void play(BusPort& port, const char* who, const std::vector<Ask>& asks) {
        uint64_t next = 0;
        int n = 0;
        for (const Ask& a : asks) {
            wait(sc_time::from_value(std::max(a.earliest, next) * kPeriod.value()) - sc_core::sc_time_stamp());
            const uint64_t sent = cycle();
            port.occupy(a.bytes);
            rows.push_back({who + std::to_string(++n), sent, cycle()});
            next = cycle() + 1;
        }
    }
    void run_dma() { play(dma, "D", dma_asks); }
    void run_core() { play(core, "C", core_asks); }
};

const std::vector<Ask> kCore = {{2, 4}, {0, 4}, {0, 4}}, kDma = {{0, 40}, {0, 40}};

TEST(Arbiter, FixedPriorityMatchesTheHandDrawnTimeline) {
    Bench b("b", BusPolicy::Fixed, 8, kCore, kDma);
    sc_core::sc_start();
    EXPECT_EQ(b.rows, (std::vector<Row>{{"D1", 0, 4}, {"C1", 2, 5}, {"C2", 6, 6}, {"C3", 7, 7}, {"D2", 5, 12}}));
    EXPECT_EQ(b.arb.stats(0).wait, 3u);
    EXPECT_EQ(b.arb.stats(1).wait, 3u);
    EXPECT_EQ(b.arb.stats(1).max_wait, 3u);
    EXPECT_EQ(b.arb.stats(0).busy + b.arb.stats(1).busy, 13u);
}

TEST(Arbiter, RoundRobinMatchesTheHandDrawnTimeline) {
    Bench b("b", BusPolicy::RoundRobin, 8, kCore, kDma);
    sc_core::sc_start();
    EXPECT_EQ(b.rows, (std::vector<Row>{{"D1", 0, 4}, {"C1", 2, 5}, {"D2", 5, 10}, {"C2", 6, 11}, {"C3", 12, 12}}));
    EXPECT_EQ(b.arb.stats(0).wait, 8u);
    EXPECT_EQ(b.arb.stats(0).max_wait, 5u);
    EXPECT_EQ(b.arb.stats(1).wait, 1u);
}

TEST(Arbiter, AloneNobodyWaits) {
    Bench b("b", BusPolicy::Fixed, 8, {}, {{0, 40}, {0, 128}, {30, 3}, {31, 9}});
    sc_core::sc_start();
    EXPECT_EQ(b.rows, (std::vector<Row>{{"D1", 0, 4}, {"D2", 5, 20}, {"D3", 30, 30}, {"D4", 31, 32}}));
    EXPECT_EQ(b.arb.stats(1).wait, 0u);
    EXPECT_EQ(b.arb.stats(1).count, 4u);
}

TEST(Arbiter, WidthDecidesHowLongABurstTakes) {
    Bench b("b", BusPolicy::Fixed, 4, {}, {{0, 4}, {0, 5}, {0, 40}});
    sc_core::sc_start();
    EXPECT_EQ(b.rows, (std::vector<Row>{{"D1", 0, 0}, {"D2", 1, 2}, {"D3", 3, 12}}));
}

// 核心連續 1000 個週期每個週期都要：固定優先權時 DMA 等到核心停手；輪流時最多等一筆。
TEST(Arbiter, FixedPriorityStarvesTheOther) {
    Bench b("b", BusPolicy::Fixed, 8, std::vector<Ask>(1000, {0, 4}), {{0, 40}, {0, 40}});
    sc_core::sc_start();
    EXPECT_EQ(b.arb.stats(1).max_wait, 1000u);
    EXPECT_EQ(b.arb.stats(0).wait, 0u);
    EXPECT_EQ(b.rows.back(), (Row{"D2", 1005, 1009}));
}
TEST(Arbiter, RoundRobinNeverStarves) {
    Bench b("b", BusPolicy::RoundRobin, 8, std::vector<Ask>(1000, {0, 4}), std::vector<Ask>(50, {0, 128}));
    sc_core::sc_start();
    EXPECT_EQ(b.arb.stats(1).max_wait, 1u);
    EXPECT_EQ(b.arb.stats(0).max_wait, 16u);
    EXPECT_EQ(b.arb.stats(0).count, 1000u);  // 一筆都沒有不見
    EXPECT_EQ(b.arb.stats(1).count, 50u);
}

// 要排隊的讀寫，內容和錯誤也要對；取指令不排隊。
struct Data : sc_core::sc_module {
    ArbiterTlm arb{"arb", kPeriod, BusPolicy::Fixed, 8};
    Ram ram{64};
    BusTlm bus{"bus"};
    DeviceTlm dev{"dev", ram};
    BusPort core{"core"};
    explicit Data(const sc_core::sc_module_name& name) : sc_core::sc_module(name) {
        core.socket.bind(arb.in);
        arb.out.bind(bus.in);
        bus.map(0x100, 64, dev.socket);
        core.arbitrated = true;
        SC_HAS_PROCESS(Data);
        SC_THREAD(run);
    }
    void run() {
        uint32_t v = 0;
        EXPECT_EQ(core.write(0x104, 4, 0xCAFE1234), MemResult::Ok);
        wait(kPeriod - sc_time::from_value(sc_core::sc_time_stamp().value() % kPeriod.value()));
        EXPECT_EQ(core.read(0x106, 2, v), MemResult::Ok);
        EXPECT_EQ(v, 0xCAFEu);
        wait(kPeriod - sc_time::from_value(sc_core::sc_time_stamp().value() % kPeriod.value()));
        EXPECT_EQ(core.read(0x200, 4, v), MemResult::AccessFault);  // 失敗也佔一個週期
        EXPECT_EQ(arb.stats(0).count, 3u);
        const sc_time before = sc_core::sc_time_stamp();
        EXPECT_EQ(core.fetch(0x104, v), MemResult::Ok);
        EXPECT_EQ(v, 0xCAFE1234u);
        EXPECT_EQ(sc_core::sc_time_stamp(), before);
        EXPECT_EQ(arb.stats(0).count, 3u);
        done = true;
    }
    bool done = false;
};
TEST(Arbiter, DataAndErrorsPassThroughAndFetchesDoNotQueue) {
    Data d("d");
    sc_core::sc_start();
    EXPECT_TRUE(d.done);
}
}  // namespace
