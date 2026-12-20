// 再量化的 10 萬組向量（Step 11）：C++ 功能模型 vs NumPy 參考實作（scripts/golden/quant.py）。
//
// 向量檔由 scripts/gen_quant_vectors.py 產生（格式見它的開頭）。不同時印出第一個不同的那一筆：
// 輸入、兩邊的 MBQM、兩邊的最後結果，從這裡就能看出錯在哪一步。
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "bitexact/npu/quant.h"

namespace npu = bitexact::npu;

namespace {

std::vector<unsigned char> read_vectors(const char* name, const char* magic, uint32_t record_size,
                                        uint32_t& count) {
    std::ifstream f(std::string(BITEXACT_VECTOR_DIR) + "/" + name, std::ios::binary);
    std::vector<unsigned char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    count = 0;
    if (d.size() < 16 || std::memcmp(d.data(), magic, 4) != 0) return {};
    uint32_t version = 0, size = 0;
    std::memcpy(&version, d.data() + 4, 4);  // x86 和 RISC-V 都是小端序，和檔案一樣
    std::memcpy(&count, d.data() + 8, 4);
    std::memcpy(&size, d.data() + 12, 4);
    if (version != 1 || size != record_size || d.size() != 16 + static_cast<size_t>(count) * size) return {};
    return d;
}

template <typename T>
T field(const unsigned char* p) {
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

TEST(QuantVectors, RequantizeMatchesTheNumpyReference) {
    uint32_t n = 0;
    const auto d = read_vectors("requant.bin", "BXRQ", 15, n);
    ASSERT_EQ(n, 100000u) << "test/vectors/requant.bin 讀不到或格式不對（scripts/gen_quant_vectors.py 產生）";
    uint32_t mismatches = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const unsigned char* r = d.data() + 16 + static_cast<size_t>(i) * 15;
        const auto acc = field<int32_t>(r), m = field<int32_t>(r + 4);
        const int shift = field<int8_t>(r + 8), zp = field<int8_t>(r + 9);
        const auto want_mbqm = field<int32_t>(r + 10);
        const auto want = field<int8_t>(r + 14);
        const int32_t got_mbqm = npu::multiply_by_quantized_multiplier(acc, m, shift);
        const int8_t got = npu::requantize(acc, m, shift, zp);
        if (got_mbqm != want_mbqm || got != want) {
            if (mismatches == 0)
                ADD_FAILURE() << "第一個不同：第 " << i << " 筆 acc=" << acc << " m=" << m << " shift=" << shift
                              << " zp=" << zp << "\n  MBQM：C++ " << got_mbqm << "，NumPy " << want_mbqm
                              << "\n  結果：C++ " << int{got} << "，NumPy " << int{want};
            ++mismatches;
        }
    }
    EXPECT_EQ(mismatches, 0u) << "共 " << mismatches << " 筆不同（" << n << " 筆中）";
}

TEST(QuantVectors, QuantizeMultiplierMatchesTheNumpyReference) {
    uint32_t n = 0;
    const auto d = read_vectors("qmult.bin", "BXQM", 16, n);
    ASSERT_EQ(n, 10000u) << "test/vectors/qmult.bin 讀不到或格式不對";
    uint32_t mismatches = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const unsigned char* r = d.data() + 16 + static_cast<size_t>(i) * 16;
        const auto real = field<double>(r);
        const npu::QuantizedMultiplier want{field<int32_t>(r + 8), field<int32_t>(r + 12)};
        const npu::QuantizedMultiplier got = npu::quantize_multiplier(real);
        if (!(got == want)) {
            if (mismatches == 0)
                ADD_FAILURE() << "第一個不同：第 " << i << " 筆 real=" << real << "\n  C++ (" << got.multiplier
                              << ", " << got.shift << ")，NumPy (" << want.multiplier << ", " << want.shift << ")";
            ++mismatches;
        }
    }
    EXPECT_EQ(mismatches, 0u) << "共 " << mismatches << " 筆不同";
}

}  // namespace
