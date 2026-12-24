// tlm/demo.cpp — 見 demo.h。
#include "demo.h"

#include <cstdio>

#include "delay_line.h"
#include "timer.h"

namespace bitexact::tlm {
namespace {
using sc_core::sc_time;
using sc_core::SC_NS;

double now_ns() { return sc_core::sc_time_stamp() / sc_time(1, SC_NS); }

// 在 t = 10 設 50 ns；在 t = 100 設 50 ns、t = 120 取消。中間沒有事情，模擬器直接跳過去。
struct TimerUser : sc_core::sc_module {
    Timer timer{"timer"};
    explicit TimerUser(const sc_core::sc_module_name& name) : sc_core::sc_module(name) {
        SC_HAS_PROCESS(TimerUser);
        SC_THREAD(drive);
        SC_METHOD(on_expired);
        sensitive << timer.expired;
        dont_initialize();
    }
    void drive() {
        wait(sc_time(10, SC_NS));
        std::printf("t = %3.0f  設定 50 ns\n", now_ns());
        timer.start(sc_time(50, SC_NS));
        wait(sc_time(90, SC_NS));
        std::printf("t = %3.0f  設定 50 ns\n", now_ns());
        timer.start(sc_time(50, SC_NS));
        wait(sc_time(20, SC_NS));
        std::printf("t = %3.0f  取消\n", now_ns());
        timer.cancel();
    }
    void on_expired() { std::printf("t = %3.0f  時間到\n", now_ns()); }
};

// 三列的延遲線，每個時脈上升緣換一次輸入；印出每個週期的輸出。Reg 換成一般變數，兩種登記順序的結果就不同。
template <class Reg>
struct LineUser : sc_core::sc_module {
    sc_core::sc_clock clk{"clk", 10, SC_NS, 0.5, 1005, SC_NS};
    sc_core::sc_signal<bool> rst_n{"rst_n"};
    sc_core::sc_vector<sc_core::sc_signal<int32_t>> d{"d", 3}, q{"q", 3};
    DelayLine<Reg> line;
    const char* what;
    LineUser(const sc_core::sc_module_name& name, Order order, const char* w)
        : sc_core::sc_module(name), line("line", 3, order), what(w) {
        line.clk(clk);
        line.rst_n(rst_n);
        line.d(d);
        line.q(q);
        SC_HAS_PROCESS(LineUser);
        SC_THREAD(drive);
    }
    std::string out;
    void drive() {
        rst_n = true;
        wait(sc_time(1000, SC_NS));
        for (int t = 1; t <= 6; ++t) {
            for (auto& x : d) x = t;
            wait(sc_time(4, SC_NS));  // 上升緣（+5）之前讀：這個週期的值
            out += "  " + std::to_string(q[2].read());
            wait(sc_time(6, SC_NS));
        }
    }
};
}  // namespace

int run_demo() {
    std::printf("計時器（SC_THREAD）\n");
    TimerUser user("user");
    LineUser<sc_core::sc_signal<int32_t>> a("a", Order::ForwardFirst, "sc_signal，先登記第一格"), b("b", Order::BackwardFirst, "sc_signal，先登記最後一格");
    LineUser<PlainReg> c("c", Order::ForwardFirst, "一般變數，先登記第一格"), e("e", Order::BackwardFirst, "一般變數，先登記最後一格");
    sc_core::sc_start(sc_time(2000, SC_NS));
    std::printf("\n延遲線的第 2 列，輸入是 1 2 3 4 5 6，應該晚 2 個週期\n");
    const auto show = [](const char* what, const std::string& out) { std::printf("%s：%s\n", what, out.c_str()); };
    show(a.what, a.out);
    show(b.what, b.out);
    show(c.what, c.out);
    show(e.what, e.out);
    return 0;
}

}  // namespace bitexact::tlm
