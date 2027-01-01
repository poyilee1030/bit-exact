// rtl/gemm.sv：一整次矩陣乘法。輸出、累加值、每個週期在做什麼，都和架構模型（MacArray::gemm）相同；
// 週期數等於規格 4.2 的 G(P, K, M)，容差 0。
#include <gtest/gtest.h>

#include <Vgemm.h>
#include <Vgemm_n2.h>

#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <vector>

#include "bitexact/npu/mac_array.h"
#include "bitexact/npu/quant.h"
#include "dut.h"

namespace {
namespace npu = bitexact::npu;
using bitexact::rtl_test::ClockedDut;
using bitexact::rtl_test::from_bits;
using bitexact::rtl_test::to_bits;
using npu::ArrayEvent;

constexpr int64_t kMin = std::numeric_limits<int32_t>::min(), kMax = std::numeric_limits<int32_t>::max();
constexpr size_t u(int v) { return static_cast<size_t>(v); }

struct Problem {
    int P, K, M;
    std::vector<int32_t> X;  // P×K，已經減過 zero point
    std::vector<int8_t> W;   // K×M
    std::vector<int32_t> bias, mult;
    std::vector<int> shift;
    int zp = 0, act_min = -128, act_max = 127;
};

template <class Model, int N>
class Gemm {
  public:
    explicit Gemm(const std::string& name) : dut_(name) {
        dut_->start = 0;
        dut_->rst_n = 0;
        dut_.tick();
        dut_->rst_n = 1;
    }
    bool overflowed() const { return overflowed_; }

    // 跑一題，每個週期都比；back_to_back = true 時在最後一個週期就按下一題的 start，中間不空週期。
    bool matches(const Problem& a, bool back_to_back = false) {
        // 標準答案：架構模型的事件與累加值，再用 C++ 的 requantize 變成 int8。
        std::vector<std::vector<ArrayEvent>> events;
        std::vector<int64_t> acc(u(a.P * a.M));
        for (int p = 0; p < a.P; ++p)
            for (int m = 0; m < a.M; ++m) acc[u(p * a.M + m)] = a.bias[u(m)];
        const uint64_t cycles = npu::MacArray(N).gemm(a.P, a.K, a.M, a.X, a.W, acc, [&](const ArrayEvent& e) {
            if (events.size() <= e.cycle) events.resize(e.cycle + 1);
            events[e.cycle].push_back(e);
        });
        overflowed_ = false;
        if (!pending_) start(a);  // 上一題已經替這一題按過 start 時，現在就是週期 0
        pending_ = false;
        set_dims(a);
        for (uint64_t t = 0; t < cycles; ++t) {
            dut_.settle();  // 先看它要哪一筆，再把資料放上來（同一個週期）
            supply(a);
            dut_.settle();
            const std::string diff = compare(a, acc, t < events.size() ? events[t] : std::vector<ArrayEvent>{}, t + 1 == cycles);
            if (!diff.empty()) {
                ADD_FAILURE() << "N = " << N << "，P " << a.P << " K " << a.K << " M " << a.M << "\n週期 " << t << "、" << diff;
                return false;
            }
            overflowed_ = overflowed_ || dut_->overflow;
            dut_->start = back_to_back && t + 1 == cycles;
            pending_ = dut_->start;
            dut_.tick();
            dut_->start = 0;
        }
        return true;
    }

  private:
    void set_dims(const Problem& a) {
        dut_->dim_p = static_cast<uint16_t>(a.P);
        dut_->dim_k = static_cast<uint16_t>(a.K);
        dut_->dim_m = static_cast<uint16_t>(a.M);
        dut_->zp = static_cast<uint8_t>(to_bits<8>(a.zp));
        dut_->act_min = static_cast<uint8_t>(to_bits<8>(a.act_min));
        dut_->act_max = static_cast<uint8_t>(to_bits<8>(a.act_max));
    }
    void start(const Problem& a) {
        set_dims(a);
        dut_->start = 1;
        dut_.tick();
        dut_->start = 0;
    }
    // 引擎說「第 k_base + cnt 列」「第 cnt 個向量」，就放上那一筆；超出範圍的放垃圾值（引擎要自己換成 0）。
    void supply(const Problem& a) {
        const int k_base = dut_->k_base, m_base = dut_->m_base, cnt = dut_->cnt;
        for (int i = 0; i < N; ++i) {
            const int k = k_base + cnt, m = m_base + i, row = k_base + i;
            dut_->weight[u(i)] = static_cast<uint8_t>(k < a.K && m < a.M ? to_bits<8>(a.W[u(k * a.M + m)]) : 0x7F);
            // 第 0 列早一個週期讀：這個週期要的是下一個向量；不讀的週期放垃圾值。
            const int p = i > 0 ? (dut_->streaming ? cnt : a.P) : !dut_->lead ? a.P : dut_->loading ? 0 : cnt + 1;
            dut_->x[u(i)] = static_cast<uint16_t>(p < a.P && row < a.K ? to_bits<9>(a.X[u(p * a.K + row)]) : 0xFF);
            dut_->bias[u(i)] = m < a.M ? to_bits<32>(a.bias[u(m)]) : 0x7FFFFFFF;
            dut_->mult[u(i)] = m < a.M ? to_bits<32>(a.mult[u(m)]) : 0x7FFFFFFF;
            dut_->shift[u(i)] = static_cast<uint8_t>(m < a.M ? to_bits<6>(a.shift[u(m)]) : 5);
        }
    }
    static std::string doing(bool yes, const char* what, int i, const char* unit) {
        return yes ? what + std::to_string(i) + unit : std::string("沒有");
    }
    std::string compare(const Problem& a, const std::vector<int64_t>& acc, const std::vector<ArrayEvent>& events, bool last) {
        int load_row = -1, stream_p = -1, requant_p = -1, write_p = -1;
        for (const ArrayEvent& e : events) {
            if (e.kind == ArrayEvent::LoadRow) load_row = e.row;
            if (e.kind == ArrayEvent::Mac && e.row == 0 && e.col == 0) stream_p = e.p;  // 向量進陣列的那個週期
            if (e.kind == ArrayEvent::Requant) requant_p = e.p;
            if (e.kind == ArrayEvent::Write) write_p = e.p;
        }
        if (dut_->loading != (load_row >= 0) || (load_row >= 0 && dut_->cnt != load_row))
            return "RTL " + doing(dut_->loading, "載入第 ", dut_->cnt, " 列") + "，模型 " + doing(load_row >= 0, "載入第 ", load_row, " 列");
        if (dut_->streaming != (stream_p >= 0) || (stream_p >= 0 && dut_->cnt != stream_p))
            return "RTL " + doing(dut_->streaming, "送進第 ", dut_->cnt, " 個向量") + "，模型 " +
                   doing(stream_p >= 0, "送進第 ", stream_p, " 個向量");
        if (dut_->requant != (requant_p >= 0) || (requant_p >= 0 && dut_->cnt != requant_p))
            return "RTL " + doing(dut_->requant, "再量化第 ", dut_->cnt, " 個位置") + "，模型 " +
                   doing(requant_p >= 0, "再量化第 ", requant_p, " 個位置");
        if (dut_->done != last || dut_->ready != last) return "done／ready 只能在最後一個週期是 1";
        // 寫出去的 int8：比讀累加值晚 4 個週期（再量化的管線），所以和讀累加值分開比。
        for (int c = 0; c < N; ++c) {
            const int m = dut_->m_base + c;
            if (dut_->out_valid[u(c)] != (write_p >= 0 && m < a.M))
                return "第 " + std::to_string(m) + " 個通道的 out_valid 不對（模型：" + doing(write_p >= 0, "寫第 ", write_p, " 個位置") + "）";
            if (write_p < 0 || m >= a.M) continue;
            const int64_t v = acc[u(write_p * a.M + m)];
            if (v < kMin || v > kMax) continue;  // 溢位的那一格：答案沒有意義
            const int out = npu::requantize(static_cast<int32_t>(v), a.mult[u(m)], a.shift[u(m)], a.zp, a.act_min, a.act_max);
            if (from_bits<8>(dut_->out_data[u(c)]) != out)
                return "輸出 (p, m) = (" + std::to_string(write_p) + ", " + std::to_string(m) + ")：int8 是 " +
                       std::to_string(from_bits<8>(dut_->out_data[u(c)])) + "，模型 " + std::to_string(out);
        }
        for (int c = 0; c < N; ++c)
            if (dut_->acc_valid[u(c)] != (requant_p >= 0 && dut_->m_base + c < a.M))
                return "第 " + std::to_string(dut_->m_base + c) + " 個通道的 acc_valid 不對";
        if (requant_p < 0) return dut_->overflow ? "不在再量化，卻舉起 overflow" : "";
        bool over = false;  // 這個週期該不該舉起 overflow
        for (int c = 0; c < N; ++c) {
            const int m = dut_->m_base + c;
            if (m >= a.M) continue;
            const std::string at = "輸出 (p, m) = (" + std::to_string(requant_p) + ", " + std::to_string(m) + ")：";
            const int64_t want = acc[u(requant_p * a.M + m)];
            const int64_t got = static_cast<int64_t>(dut_->out_acc[u(c)] << 31) >> 31;  // 33 位元有號數
            if (got != want) return at + "RTL 的累加值 " + std::to_string(got) + "，模型 " + std::to_string(want);
            over = over || want < kMin || want > kMax;
        }
        if (dut_->overflow != over)
            return "再量化第 " + std::to_string(requant_p) + " 個位置：overflow 是 " + std::to_string(dut_->overflow) +
                   "，應該是 " + std::to_string(over);
        return "";
    }
    ClockedDut<Model> dut_;
    bool overflowed_ = false, pending_ = false;
};

uint64_t formula(int n, int P, int K, int M) {  // 規格 4.2 的 G，另外寫一次
    const int tk = (K + n - 1) / n, tm = (M + n - 1) / n;
    return static_cast<uint64_t>(tm * (tk * (3 * n + P - 2) + P + 4));
}

Problem random_problem(std::mt19937_64& rng, int P, int K, int M) {
    const auto in = [&](int lo, int hi) { return lo + static_cast<int>(rng() % static_cast<uint64_t>(hi - lo + 1)); };
    Problem a{P, K, M, {}, {}, {}, {}, {}};
    for (int i = 0; i < P * K; ++i) a.X.push_back(in(-255, 255));
    for (int i = 0; i < K * M; ++i) a.W.push_back(static_cast<int8_t>(in(-128, 127)));
    for (int i = 0; i < M; ++i) {
        a.bias.push_back(in(-100000, 100000));
        a.mult.push_back(in(1 << 30, std::numeric_limits<int32_t>::max()));
        a.shift.push_back(in(-14, -4));
    }
    a.zp = in(-128, 127);
    a.act_min = in(-128, 0);
    a.act_max = in(0, 127);
    return a;
}

// 規格 4.4 的例子 B：N = 2、P = 2、K = 3、M = 3，36 個週期；補 0 的列與行花週期，但不寫進輸出。
TEST(GemmRtl, ExampleB) {
    ASSERT_EQ(formula(2, 2, 3, 3), 36u);
    Gemm<Vgemm_n2, 2> g("gemm_ExampleB");
    EXPECT_TRUE(g.matches({2, 3, 3, {1, -2, 3, 4, 5, -6}, {1, 2, 3, -4, 5, -6, 7, 8, -9}, {10, 20, 30},
                           {1 << 30, 1 << 30, 1 << 30}, {0, 0, 0}}));
}

template <class Model, int N>
void random_problems(uint64_t seed, bool back_to_back) {
    Gemm<Model, N> g("gemm_Random" + std::to_string(N) + (back_to_back ? "_b2b" : ""));
    std::mt19937_64 rng(seed);
    const auto in = [&](int lo, int hi) { return lo + static_cast<int>(rng() % static_cast<uint64_t>(hi - lo + 1)); };
    for (int i = 0; i < (back_to_back ? 300 : 1000); ++i) {
        const int P = i % 100 == 0 ? 256 : in(1, 10), K = in(1, 4 * N), M = in(1, 3 * N);  // 每 100 題用滿一次累加器的 256 列
        const Problem a = random_problem(rng, P, K, M);
        ASSERT_TRUE(g.matches(a, back_to_back)) << "第 " << i << " 題";
        std::vector<int64_t> acc(u(P * M));
        ASSERT_EQ(npu::MacArray(N).gemm(P, K, M, a.X, a.W, acc), formula(N, P, K, M));
    }
}
TEST(GemmRtl, RandomN2) { random_problems<Vgemm_n2, 2>(23, false); }
TEST(GemmRtl, RandomN8) { random_problems<Vgemm, 8>(24, false); }
// 最後一個週期就按下一次的 start：中間一個週期都不空（depthwise 每個輸入通道一次，Step 24 會這樣用）。
TEST(GemmRtl, BackToBack) { random_problems<Vgemm, 8>(25, true); }

// 溢位只看最後的值（決策 D27）：剛好到界線、超出 1、中途超出但最後回到範圍內。
TEST(GemmRtl, OverflowLooksAtTheFinalValue) {
    Gemm<Vgemm, 8> g("gemm_Overflow");
    const auto one = [](int64_t bias, std::vector<int32_t> x) {
        const int K = static_cast<int>(x.size());
        return Problem{1, K, 1, std::move(x), std::vector<int8_t>(u(K), 1), {static_cast<int32_t>(bias)}, {1 << 30}, {0}};
    };
    EXPECT_TRUE(g.matches(one(kMax - 5, {5})));
    EXPECT_FALSE(g.overflowed()) << "剛好 2^31 − 1";
    EXPECT_TRUE(g.matches(one(kMax - 5, {6})));
    EXPECT_TRUE(g.overflowed()) << "超出 1";
    EXPECT_TRUE(g.matches(one(kMin + 5, {-5})));
    EXPECT_FALSE(g.overflowed()) << "剛好 −2^31";
    EXPECT_TRUE(g.matches(one(kMin + 5, {-6})));
    EXPECT_TRUE(g.overflowed()) << "往負的方向超出 1";
    std::vector<int32_t> back(16, 0);  // 第一塊加 100（超出），第二塊減 100（回來）
    back[0] = 100;
    back[8] = -100;
    EXPECT_TRUE(g.matches(one(kMax - 5, back)));
    EXPECT_FALSE(g.overflowed()) << "中途超出、最後回到範圍內";
}

// K 最多 8180（規格 1、npu_pkg 的 ACC_W）：全部都是最大的乘積、bias 也在同一側，33 位元仍然放得下。
TEST(GemmRtl, LargestK) {
    Gemm<Vgemm, 8> g("gemm_LargestK");
    Problem a{1, 8180, 1, std::vector<int32_t>(8180, 255), std::vector<int8_t>(8180, -128), {static_cast<int32_t>(kMin)}, {1 << 30}, {0}};
    EXPECT_TRUE(g.matches(a));
    EXPECT_TRUE(g.overflowed());
}
}  // namespace
