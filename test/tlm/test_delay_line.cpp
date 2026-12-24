// tlm/delay_line.h：和 Step 20 的 RTL 同一批輸入。標準答案是規格 4.1 的一句話「第 r 列晚 r 個週期」；
// 有建 RTL 時，另外和 rtl/skew_delay.sv 逐週期比。
#include "delay_line.h"

#include <gtest/gtest.h>

#include <array>
#include <random>
#include <vector>

#ifdef BITEXACT_HAVE_RTL
#include <Vskew_delay.h>
#include <verilated.h>
#endif

namespace {
using bitexact::tlm::DelayLine;
using bitexact::tlm::Order;
using bitexact::tlm::PlainReg;
using sc_core::sc_time;
using sc_core::SC_NS;

constexpr unsigned kN = 8;
using Row = std::array<int32_t, kN>;

// 一個週期 10 ns：換輸入、讓它穩定、讀輸出（上升緣之前），再撥時脈。和 test/rtl/dut.h 的順序相同。
template <class Reg>
struct Bench {
    sc_core::sc_signal<bool> clk{"clk"}, rst_n{"rst_n"};
    sc_core::sc_vector<sc_core::sc_signal<int32_t>> d{"d", kN}, q{"q", kN};
    DelayLine<Reg> line;
    explicit Bench(Order order) : line("line", kN, order) {
        line.clk(clk);
        line.rst_n(rst_n);
        line.d(d);
        line.q(q);
    }
    Row cycle(const Row& in, bool reset_n = true) {
        rst_n = reset_n;
        for (unsigned r = 0; r < kN; ++r) d[r] = in[r];
        sc_core::sc_start(5, SC_NS);
        Row out{};
        for (unsigned r = 0; r < kN; ++r) out[r] = q[r].read();
        clk = true;
        sc_core::sc_start(5, SC_NS);
        clk = false;
        return out;
    }
};

std::vector<Row> inputs() {  // 前 20 個週期每一格都不同，後 200 個是亂數（9 位元有號）
    std::vector<Row> in(220);
    std::mt19937 rng(20);
    std::uniform_int_distribution<int32_t> any(-256, 255);
    for (size_t t = 0; t < in.size(); ++t)
        for (unsigned r = 0; r < kN; ++r) in[t][r] = t < 20 ? static_cast<int32_t>(t * 10 + r) + 1 : any(rng);
    return in;
}

template <class Reg>
std::vector<Row> run(Order order) {
    Bench<Reg> b(order);
    b.cycle(Row{}, false);
    std::vector<Row> out;
    for (const Row& in : inputs()) out.push_back(b.cycle(in));
    return out;
}

void expect_spec(const std::vector<Row>& out) {
    const std::vector<Row> in = inputs();
    for (size_t t = 0; t < in.size(); ++t)
        for (unsigned r = 0; r < kN; ++r)
            ASSERT_EQ(out[t][r], t >= r ? in[t - r][r] : 0) << "週期 " << t << "、第 " << r << " 列";
}

// 程序的順序不影響結果：兩種登記順序都等於規格。
TEST(TlmDelayLine, RowRIsRCyclesLate) { expect_spec(run<sc_core::sc_signal<int32_t>>(Order::ForwardFirst)); }
TEST(TlmDelayLine, ProcessOrderDoesNotMatter) { expect_spec(run<sc_core::sc_signal<int32_t>>(Order::BackwardFirst)); }

// 突變：換成一般變數。一種順序碰巧對，另一種一個週期就衝到底：同一份程式，兩種結果。
TEST(TlmDelayLine, PlainVariablesDependOnTheOrder) {
    const std::vector<Row> in = inputs();
    Bench<PlainReg> f(Order::ForwardFirst);
    Bench<PlainReg> b(Order::BackwardFirst);
    f.cycle(Row{}, false);
    b.cycle(Row{}, false);
    size_t differ = 0;
    for (size_t t = 0; t < in.size(); ++t) differ += f.cycle(in[t]) != b.cycle(in[t]);
    EXPECT_GT(differ, 200u);
}

TEST(TlmDelayLine, ResetClearsEveryStage) {
    Bench<sc_core::sc_signal<int32_t>> b(Order::ForwardFirst);
    Row ones;
    ones.fill(1);
    for (int i = 0; i < 10; ++i) b.cycle(ones);
    b.cycle(ones, false);
    Row out = b.cycle(ones);
    EXPECT_EQ(out[0], 1);  // 第 0 列只是一條線
    for (unsigned r = 1; r < kN; ++r) EXPECT_EQ(out[r], 0) << r;
}

#ifdef BITEXACT_HAVE_RTL
TEST(TlmDelayLine, SameAsTheRtlEveryCycle) {
    Bench<sc_core::sc_signal<int32_t>> b(Order::ForwardFirst);
    VerilatedContext ctx;
    Vskew_delay rtl(&ctx);
    const auto rtl_cycle = [&rtl](const Row& in, bool reset_n) {
        rtl.clk = 0;
        rtl.rst_n = reset_n;
        for (unsigned r = 0; r < kN; ++r) rtl.d[r] = static_cast<uint16_t>(in[r] & 0x1FF);
        rtl.eval();
        Row out{};
        for (unsigned r = 0; r < kN; ++r) out[r] = (static_cast<int32_t>(rtl.q[r]) ^ 0x100) - 0x100;
        rtl.clk = 1;
        rtl.eval();
        return out;
    };
    b.cycle(Row{}, false);
    rtl_cycle(Row{}, false);
    size_t t = 0;
    for (const Row& in : inputs()) {
        ASSERT_EQ(b.cycle(in), rtl_cycle(in, true)) << "週期 " << t;
        ++t;
    }
    rtl.final();
}
#endif
}  // namespace
