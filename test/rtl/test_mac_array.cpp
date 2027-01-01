// rtl/mac_array.sv：每個週期、每個 PE 的部分和，都和架構模型（MacArray::gemm 的事件）相同。
//
// 對齊：架構模型的「週期 t」= RTL 第 t 個上升緣「之前」的那段時間。輸入換好、settle() 之後、tick() 之前讀到的
// 就是週期 t 的值（test/rtl/dut.h）。
#include <gtest/gtest.h>

#include <Vmac_array.h>
#include <Vmac_array_n2.h>
#include <Vmac_array_n4.h>

#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "bitexact/npu/mac_array.h"
#include "dut.h"

namespace {
namespace npu = bitexact::npu;
using bitexact::rtl_test::ClockedDut;
using bitexact::rtl_test::from_bits;
using bitexact::rtl_test::to_bits;
using npu::ArrayEvent;

constexpr size_t u(int v) { return static_cast<size_t>(v); }  // 陣列的索引要無號數

struct Problem {  // Y = X × W；X 是 P×K（已經減過 zero point），W 是 K×M
    int P, K, M;
    std::vector<int32_t> X;
    std::vector<int8_t> W;
    int32_t x(int p, int k) const { return k < K ? X[u(p * K + k)] : 0; }  // 超出的列、行補 0
    int32_t w(int k, int m) const { return k < K && m < M ? W[u(k * M + m)] : 0; }
};

template <class Model, int N>
class Array {
    static constexpr unsigned kPsumW = 16 + (N == 2 ? 1 : N == 4 ? 2 : 3);  // 和 mac_array.sv 的 PSUM_W 相同

  public:
    explicit Array(const std::string& name) : dut_(name) {
        idle();
        dut_->rst_n = 0;
        dut_.tick();
        dut_->rst_n = 1;
    }
    // 照規格 4.2 的順序餵一次矩陣乘法，每個週期都和架構模型比。不同時記一筆失敗、回傳 false。
    bool matches(const Problem& a) {
        std::vector<std::vector<ArrayEvent>> events;  // events[t]：架構模型在週期 t 做的事
        std::vector<int64_t> acc(static_cast<size_t>(a.P * a.M), 0);
        const uint64_t cycles = npu::MacArray(N).gemm(a.P, a.K, a.M, a.X, a.W, acc, [&](const ArrayEvent& e) {
            if (events.size() <= e.cycle) events.resize(e.cycle + 1);
            events[e.cycle].push_back(e);
        });
        uint64_t t = 0;
        for (int mt = 0; mt * N < a.M; ++mt) {
            for (int kt = 0; kt * N < a.K; ++kt) {
                for (int i = 0; i < N; ++i) {  // 載入：週期 i 載第 i 列，或第 i 行
                    idle();
                    dut_->load = 1;
                    dut_->load_at = static_cast<uint8_t>(i);
                    dut_->load_column = (kt + mt) % 2 == 1;  // 隔一塊換成一次一行：載完之後陣列裡的權重一樣
                    for (int c = 0; c < N; ++c)
                        dut_->load_w[u(c)] = static_cast<uint8_t>(
                            to_bits<8>(dut_->load_column ? a.w(kt * N + c, mt * N + i) : a.w(kt * N + i, mt * N + c)));
                    if (!cycle(t++, events)) return false;
                }
                for (int step = 0; step < a.P + 2 * N - 2; ++step) {  // 流過與排空：一個週期送進一整個向量
                    idle();
                    dut_->in_valid = step < a.P;
                    for (int r = 0; r < N && step < a.P; ++r)
                        dut_->in_x[u(r)] = static_cast<uint16_t>(to_bits<9>(a.x(step, kt * N + r)));
                    if (!cycle(t++, events)) return false;
                }
            }
            for (int p = 0; p < a.P + npu::kReadStages + npu::kRequantStages; ++p) {  // 再量化，加上等管線走完的 6 個週期：陣列閒著
                idle();
                if (!cycle(t++, events)) return false;
            }
        }
        EXPECT_EQ(t, cycles) << "測試餵的週期數和架構模型不同";
        return t == cycles;
    }

  private:
    // 沒有用到的輸入放很大的值，不放 0：陣列要是在不該看的時候看了，數字會馬上不對。
    void idle() {
        dut_->load = 0;
        dut_->in_valid = 0;
        for (int r = 0; r < N; ++r) {
            dut_->load_w[u(r)] = 0x7F;
            dut_->in_x[u(r)] = 0xFF;
        }
    }
    bool cycle(uint64_t t, const std::vector<std::vector<ArrayEvent>>& events) {
        if (t >= events.size()) {
            ADD_FAILURE() << "N = " << N << "\n週期 " << t << "、架構模型已經做完了（共 " << events.size() << " 個週期）";
            return false;
        }
        dut_.settle();
        std::array<bool, u(N)> leaving{};  // 這個週期第 c 行有沒有結果離開陣列
        std::string diff;
        for (const ArrayEvent& e : events.at(t)) {
            if (e.kind != ArrayEvent::Mac || !diff.empty()) continue;
            const int32_t got = from_bits<kPsumW>(dut_->mac[u(e.row)][u(e.col)]);
            if (got != e.psum)
                diff = "PE(" + std::to_string(e.row) + ", " + std::to_string(e.col) + ")：RTL 的部分和 " +
                       std::to_string(got) + "，模型 " + std::to_string(e.psum) + "（第 " + std::to_string(e.p) + " 個向量）";
            if (e.row == N - 1) {
                leaving[u(e.col)] = true;
                if (diff.empty() && from_bits<kPsumW>(dut_->out_psum[u(e.col)]) != e.psum)
                    diff = "第 " + std::to_string(e.col) + " 行交出的值不同";
            }
        }
        for (int c = 0; c < N && diff.empty(); ++c)
            if (dut_->out_valid[u(c)] != leaving[u(c)])
                diff = "第 " + std::to_string(c) + " 行的 out_valid 是 " + std::to_string(dut_->out_valid[u(c)]) + "，應該是 " +
                       std::to_string(leaving[u(c)]);
        dut_.tick();
        if (!diff.empty()) ADD_FAILURE() << "N = " << N << "\n週期 " << t << "、" << diff;
        return diff.empty();
    }
    ClockedDut<Model> dut_;
};

// 規格 4.3 的例子 A：表上 7 個週期的每一格（架構模型的事件已經和那張表逐格比過，Step 15）。
TEST(MacArrayRtl, ExampleA) {
    Array<Vmac_array_n2, 2> a("mac_array_ExampleA");
    EXPECT_TRUE(a.matches({3, 2, 2, {1, 2, 3, 4, 5, 6}, {1, -1, 2, 1}}));
}

template <class Model, int N>
void random_problems(uint64_t seed) {
    Array<Model, N> a("mac_array_Random" + std::to_string(N));
    std::mt19937_64 rng(seed);
    const auto in = [&](int lo, int hi) { return lo + static_cast<int>(rng() % static_cast<uint64_t>(hi - lo + 1)); };
    for (int i = 0; i < 1000; ++i) {
        Problem q{in(1, 12), in(1, 3 * N), in(1, 2 * N), {}, {}};
        for (int j = 0; j < q.P * q.K; ++j) q.X.push_back(in(-255, 255));
        for (int j = 0; j < q.K * q.M; ++j) q.W.push_back(static_cast<int8_t>(in(-128, 127)));
        ASSERT_TRUE(a.matches(q)) << "第 " << i << " 組：P " << q.P << " K " << q.K << " M " << q.M;
    }
}
TEST(MacArrayRtl, RandomN2) { random_problems<Vmac_array_n2, 2>(22); }
TEST(MacArrayRtl, RandomN4) { random_problems<Vmac_array_n4, 4>(23); }
TEST(MacArrayRtl, RandomN8) { random_problems<Vmac_array, 8>(24); }

// 部分和的寬度剛好夠：整行都是最大的乘積。少 1 位元就會變號。
TEST(MacArrayRtl, LargestPartialSums) {
    Array<Vmac_array, 8> a("mac_array_Largest");
    for (const int x : {255, -255})
        ASSERT_TRUE(a.matches({2, 8, 8, std::vector<int32_t>(16, x), std::vector<int8_t>(64, -128)}));
}

// 上一塊的權重、輸入、部分和都還留在正反器裡，下一塊不能受影響：先跑一塊很大的，再跑一塊全 0 的。
TEST(MacArrayRtl, SecondBlockIgnoresLeftovers) {
    Array<Vmac_array, 8> a("mac_array_Leftovers");
    ASSERT_TRUE(a.matches({3, 8, 8, std::vector<int32_t>(24, 255), std::vector<int8_t>(64, 127)}));
    ASSERT_TRUE(a.matches({3, 8, 8, std::vector<int32_t>(24, 0), std::vector<int8_t>(64, 127)}));
    ASSERT_TRUE(a.matches({3, 1, 1, {7, 8, 9}, {-3}}));  // 只有一格有權重：其他 63 格要換成 0
}
}  // namespace
