// tlm/timer.h：時間到剛好那一刻通知；取消、重設。
#include "timer.h"

#include <gtest/gtest.h>

#include <vector>

namespace {
using bitexact::tlm::Timer;
using sc_core::sc_time;
using sc_core::SC_NS;

struct Bench : sc_core::sc_module {
    Timer timer{"timer"};
    std::vector<double> fired;  // 每次通知的時間（ns）
    explicit Bench(const sc_core::sc_module_name& name) : sc_core::sc_module(name) {
        SC_HAS_PROCESS(Bench);
        SC_METHOD(on_expired);
        sensitive << timer.expired;
        dont_initialize();
    }
    void on_expired() { fired.push_back(sc_core::sc_time_stamp() / sc_time(1, SC_NS)); }
};
void run_to(double ns) { sc_core::sc_start(sc_time(ns, SC_NS) - sc_core::sc_time_stamp()); }

TEST(TlmTimer, FiresExactlyOnTime) {
    Bench b("b");
    run_to(100);
    b.timer.start(sc_time(50, SC_NS));
    run_to(149);
    EXPECT_TRUE(b.fired.empty());
    run_to(1000);
    EXPECT_EQ(b.fired, (std::vector<double>{150}));  // 只有一次
    EXPECT_FALSE(b.timer.armed());
}

TEST(TlmTimer, CancelledTimerStaysSilent) {
    Bench b("b");
    run_to(100);
    b.timer.start(sc_time(50, SC_NS));
    run_to(120);
    b.timer.cancel();
    run_to(1000);
    EXPECT_TRUE(b.fired.empty());
    b.timer.start(sc_time(5, SC_NS));  // 取消之後還能再用
    run_to(2000);
    EXPECT_EQ(b.fired, (std::vector<double>{1005}));
}

TEST(TlmTimer, RestartingMovesTheDeadlineBothWays) {
    Bench b("b");
    b.timer.start(sc_time(50, SC_NS));
    run_to(40);
    b.timer.start(sc_time(50, SC_NS));  // 往後：90，不是 50
    run_to(60);
    EXPECT_TRUE(b.fired.empty());
    b.timer.start(sc_time(10, SC_NS));  // 往前：70
    run_to(200);
    EXPECT_EQ(b.fired, (std::vector<double>{70}));
}

TEST(TlmTimer, ZeroDelayFiresNowAndLongDelayCostsNothing) {
    Bench b("b");
    run_to(10);
    b.timer.start(sc_core::SC_ZERO_TIME);
    run_to(11);
    b.timer.start(sc_time(3600, sc_core::SC_SEC));  // 一小時：中間沒有事件，直接跳過去
    sc_core::sc_start(sc_time(3601, sc_core::SC_SEC));
    ASSERT_EQ(b.fired.size(), 2u);
    EXPECT_EQ(b.fired[0], 10);
    EXPECT_EQ(b.fired[1], 11 + 3600e9);
}
}  // namespace
