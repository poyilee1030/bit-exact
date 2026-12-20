// 卷積的向量（Step 12）：C++ 功能模型 vs NumPy 參考實作（scripts/golden/conv.py），卷積與 depthwise 各 1000 組。
// 同一份向量也拿來驗 NPU 的架構模型（Step 15，mac_array.h）：一個週期一個週期地走，結果要一樣。
//
// 向量檔由 scripts/gen_conv_vectors.py 產生（格式見它的開頭）。不同時印出第一個不同的輸出座標 (n, y, x, c)、
// 兩邊的累加器（int32）與輸出（int8）：累加器就不同是累加錯（例如 padding），累加器相同、輸出不同是再量化錯。
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/mac_array.h"

namespace npu = bitexact::npu;
using npu::Shape;
using npu::Tensor;

namespace {

struct Reader {
    std::vector<unsigned char> d;
    size_t pos = 0;
    template <typename T>
    T get() {
        T v;
        std::memcpy(&v, d.data() + pos, sizeof v);  // 檔案和 x86 都是小端序
        pos += sizeof v;
        return v;
    }
    template <typename T>
    void fill(std::vector<T>& out, size_t n) {
        out.resize(n);
        for (auto& v : out) v = get<T>();
    }
    bool ok(size_t need) const { return pos + need <= d.size(); }
};

std::string where(const Shape& s, size_t i) {
    std::ostringstream o;  // NHWC 的第 i 個 → (n, y, x, c)
    const auto c = static_cast<size_t>(s.c), w = static_cast<size_t>(s.w), h = static_cast<size_t>(s.h);
    o << "(n=" << i / (c * w * h) << ", y=" << i / (c * w) % h << ", x=" << i / c % w << ", c=" << i % c << ")";
    return o.str();
}

void check_file(const char* name, const char* magic, bool depthwise, bool cycle = false) {
    std::ifstream f(std::string(BITEXACT_VECTOR_DIR) + "/" + name, std::ios::binary);
    Reader r{std::vector<unsigned char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>())};
    ASSERT_GE(r.d.size(), 12u) << name << " 讀不到（scripts/gen_conv_vectors.py 產生）";
    ASSERT_EQ(std::memcmp(r.d.data(), magic, 4), 0);
    r.pos = 4;
    ASSERT_EQ(r.get<uint32_t>(), 1u);
    const uint32_t cases = r.get<uint32_t>();
    ASSERT_EQ(cases, 1000u);
    uint32_t bad_cases = 0;
    for (uint32_t k = 0; k < cases; ++k) {
        ASSERT_TRUE(r.ok(60)) << name << " 在第 " << k << " 組截斷";
        int32_t h[15];
        for (auto& v : h) v = r.get<int32_t>();
        const Shape in_shape{h[0], h[1], h[2], h[3]};
        const int fh = h[4], fw = h[5], cout = h[6];
        npu::ConvParams p;
        p.stride_h = h[7];
        p.stride_w = h[8];
        p.padding = h[9] ? npu::Padding::Same : npu::Padding::Valid;
        p.depth_multiplier = h[10];
        p.input_zero_point = h[11];
        p.output_zero_point = h[12];
        p.act_min = h[13];
        p.act_max = h[14];
        auto truncated = [&](size_t need) {
            if (r.ok(need)) return false;
            ADD_FAILURE() << name << " 在第 " << k << " 組截斷";
            return true;
        };
        if (cout < 1 || in_shape.n < 1 || in_shape.h < 1 || in_shape.w < 1 || in_shape.c < 1 || fh < 1 || fw < 1 ||
            p.stride_h < 1 || p.stride_w < 1) {
            ADD_FAILURE() << name << " 第 " << k << " 組的標頭不合理";
            return;
        }
        if (truncated(static_cast<size_t>(cout) * 12)) return;
        std::vector<int32_t> bias;
        for (int c = 0; c < cout; ++c) {
            p.output_multiplier.push_back(r.get<int32_t>());
            p.output_shift.push_back(r.get<int32_t>());
            bias.push_back(r.get<int32_t>());
        }
        Tensor<int8_t> in(in_shape);
        Tensor<int8_t> w(depthwise ? Shape{1, fh, fw, cout} : Shape{cout, fh, fw, in_shape.c});
        if (truncated(in_shape.elements() + w.shape().elements())) return;
        r.fill(in.data(), in_shape.elements());
        r.fill(w.data(), w.shape().elements());
        const Shape out_shape{in_shape.n, npu::conv_output_size(in_shape.h, fh, p.stride_h, p.padding),
                              npu::conv_output_size(in_shape.w, fw, p.stride_w, p.padding), cout};
        std::vector<int32_t> want_acc;
        std::vector<int8_t> want_out;
        if (out_shape.h < 1 || out_shape.w < 1 || truncated(out_shape.elements() * 5)) return;
        r.fill(want_acc, out_shape.elements());
        r.fill(want_out, out_shape.elements());

        Tensor<int32_t> acc(Shape{1, 1, 1, 1});
        Tensor<int8_t> out(Shape{1, 1, 1, 1});
        try {
            const npu::NpuConfig cfg;  // N = 8；架構模型的函式本身不檢查緩衝區（那是整層的事，規格第 8 節）
            if (cycle)
                out = depthwise ? npu::cycle_depthwise_conv2d(in, w, bias, p, cfg, nullptr, &acc)
                                : npu::cycle_conv2d(in, w, bias, p, cfg, nullptr, &acc);
            else
                out = depthwise ? npu::depthwise_conv2d(in, w, bias, p, &acc) : npu::conv2d(in, w, bias, p, &acc);
        } catch (const std::exception& e) {
            ADD_FAILURE() << name << " 第 " << k << " 組：C++ 丟出例外：" << e.what();
            ++bad_cases;
            continue;
        }
        if (!(out.shape() == out_shape)) {
            if (bad_cases == 0) ADD_FAILURE() << name << " 第 " << k << " 組：輸出形狀不同";
            ++bad_cases;
            continue;
        }
        for (size_t i = 0; i < out_shape.elements(); ++i) {
            if (acc.data()[i] == want_acc[i] && out.data()[i] == want_out[i]) continue;
            if (bad_cases == 0)
                ADD_FAILURE() << name << " 第一個不同：第 " << k << " 組、輸出座標 " << where(out_shape, i)
                              << "\n  形狀：輸入 " << in_shape.h << "×" << in_shape.w << "×" << in_shape.c << "、濾波器 "
                              << fh << "×" << fw << "、stride " << p.stride_h << "×" << p.stride_w << "、"
                              << (h[9] ? "SAME" : "VALID") << "、輸入 zero point " << p.input_zero_point
                              << "\n  累加器：C++ " << acc.data()[i] << "，NumPy " << want_acc[i]
                              << "\n  輸出：  C++ " << int{out.data()[i]} << "，NumPy " << int{want_out[i]};
            ++bad_cases;
            break;
        }
    }
    EXPECT_EQ(bad_cases, 0u) << name << "：" << bad_cases << " 組有不同（共 " << cases << " 組）";
    EXPECT_EQ(r.pos, r.d.size()) << name << " 讀完之後還有剩";
}

TEST(ConvVectors, Conv2dMatchesTheNumpyReference) { check_file("conv.bin", "BXCV", false); }
TEST(ConvVectors, DepthwiseMatchesTheNumpyReference) { check_file("dwconv.bin", "BXDW", true); }
TEST(CycleVectors, Conv2dMatchesTheNumpyReference) { check_file("conv.bin", "BXCV", false, true); }
TEST(CycleVectors, DepthwiseMatchesTheNumpyReference) { check_file("dwconv.bin", "BXDW", true, true); }

}  // namespace
