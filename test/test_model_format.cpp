// 模型檔格式（Step 13）：正確的檔案讀得進來、跑得出手算的結果；損壞的檔案拒收並說明原因。
// 檔案的內容在測試裡一個位元組一個位元組組出來（格式見 docs/model-format.md）。
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "bitexact/npu/model.h"

namespace npu = bitexact::npu;
using npu::Model;
using npu::ModelError;

namespace {

struct Bytes {
    std::vector<unsigned char> b;
    template <typename T>
    Bytes& put(T v) {
        unsigned char tmp[sizeof v];
        std::memcpy(tmp, &v, sizeof v);
        b.insert(b.end(), tmp, tmp + sizeof v);
        return *this;
    }
    Bytes& raw(const char* s) {
        b.insert(b.end(), s, s + std::strlen(s));
        return *this;
    }
};

// 輸入 2×2×1（zero point 0）→ 1×1 conv2d（1→2，權重 [1, -1]，× 1）→ max_pool 2×2 → fully_connected（2→1，權重 [1, 1]）
Bytes tiny_model() {
    Bytes m;
    m.raw("BXNN").put<uint32_t>(1).put<uint32_t>(3);
    m.put<int32_t>(2).put<int32_t>(2).put<int32_t>(1).put<float>(0.1f).put<int32_t>(0);
    // conv2d：10 個 i32 + f32 + 2 × 3 個 i32 + 2 個權重 = 40 + 4 + 24 + 2 = 70
    m.put<uint32_t>(1).put<uint32_t>(70);
    for (int32_t v : {1, 1, 1, 2, 1, 1, 0, -128, 127, 0}) m.put<int32_t>(v);
    m.put<float>(0.1f);
    for (int c = 0; c < 2; ++c) m.put<int32_t>(1 << 30).put<int32_t>(1).put<int32_t>(0);  // × 1、沒有 bias
    m.put<int8_t>(1).put<int8_t>(-1);
    // max_pool：7 個 i32
    m.put<uint32_t>(3).put<uint32_t>(28);
    for (int32_t v : {2, 2, 2, 2, 0, -128, 127}) m.put<int32_t>(v);
    // fully_connected：5 個 i32 + f32 + 1 × 3 個 i32 + 2 個權重 = 20 + 4 + 12 + 2 = 38
    m.put<uint32_t>(6).put<uint32_t>(38);
    for (int32_t v : {2, 1, -128, 127, 0}) m.put<int32_t>(v);
    m.put<float>(0.1f);
    m.put<int32_t>(1 << 30).put<int32_t>(1).put<int32_t>(5);  // × 1、bias 5
    m.put<int8_t>(1).put<int8_t>(1);
    return m;
}

// 位置：標頭 32 位元組；第一層的種類在 32、B 在 36、內容從 40 開始（70 位元組）；
// 第二層從 110 開始（8 + 28）；第三層從 146 開始，內容從 154 開始。
constexpr size_t kL1Type = 32, kL1Size = 36, kL1Body = 40, kL2Body = 118, kL3Body = 154;

std::string error_of(const std::vector<unsigned char>& bytes) {
    try {
        Model::parse(bytes);
    } catch (const ModelError& e) {
        return e.what();
    }
    return "（沒有拒收）";
}

TEST(ModelFormat, TinyModelLoadsAndRuns) {
    const Model m = Model::parse(tiny_model().b);
    ASSERT_EQ(m.layers().size(), 3u);
    EXPECT_EQ(m.layers()[0].type, npu::LayerType::Conv2d);
    EXPECT_EQ(m.layers()[2].output_shape, (npu::Shape{1, 1, 1, 1}));
    npu::Tensor<int8_t> in(npu::Shape{1, 2, 2, 1});
    in.data() = {3, -7, 10, 2};
    const auto outs = m.run(in);
    ASSERT_EQ(outs.size(), 3u);
    // conv：通道 0 = x、通道 1 = -x；max_pool：max(x) = 10、max(-x) = 7；fc：10 + 7 + 5 = 22
    EXPECT_EQ(outs[1].out.at(0, 0, 0, 0), 10);
    EXPECT_EQ(outs[1].out.at(0, 0, 0, 1), 7);
    EXPECT_EQ(outs[2].out.at(0, 0, 0, 0), 22);
    ASSERT_TRUE(outs[2].acc.has_value());
    EXPECT_EQ(outs[2].acc->at(0, 0, 0, 0), 22);
    EXPECT_FALSE(outs[1].acc.has_value());
    EXPECT_STREQ(npu::layer_name(npu::LayerType::FullyConnected), "fully_connected");
}

TEST(ModelFormat, RejectsBadHeaders) {
    auto b = tiny_model().b;
    b[0] = 'X';
    EXPECT_NE(error_of(b).find("魔術字"), std::string::npos) << error_of(b);
    b = tiny_model().b;
    b[4] = 2;
    EXPECT_NE(error_of(b).find("版本"), std::string::npos) << error_of(b);
    b = tiny_model().b;
    b.resize(10);
    EXPECT_NE(error_of(b).find("截斷"), std::string::npos) << error_of(b);
}

TEST(ModelFormat, RejectsLengthMismatchAndTruncation) {
    auto b = tiny_model().b;
    b[kL1Size] = 71;  // 第一層的 B：70 → 71
    EXPECT_NE(error_of(b).find("位元組數"), std::string::npos) << error_of(b);
    b = tiny_model().b;
    b.pop_back();
    EXPECT_NE(error_of(b).find("截斷"), std::string::npos) << error_of(b);
    b = tiny_model().b;
    b.push_back(0);
    EXPECT_NE(error_of(b).find("多餘"), std::string::npos) << error_of(b);
}

TEST(ModelFormat, RejectsUnknownLayer) {
    auto b = tiny_model().b;
    b[kL1Type] = 9;  // 第一層的種類
    EXPECT_NE(error_of(b).find("不認得的層"), std::string::npos) << error_of(b);
}

TEST(ModelFormat, RejectsShapesThatDoNotChain) {
    auto m = tiny_model();
    // 全連接的 K：2 → 3（上一層輸出 1×1×2，K 應該是 2）。K 在第三層內容的第一個 i32。
    m.b[kL3Body] = 3;
    EXPECT_NE(error_of(m.b).find("K"), std::string::npos) << error_of(m.b);
}

TEST(ModelFormat, RejectsParametersOutsideTheSpec) {
    auto b = tiny_model().b;
    b[kL1Body + 68] = 0x80;  // 第一層的第一個權重：-128
    EXPECT_NE(error_of(b).find("-128"), std::string::npos) << error_of(b);
}

// 檔案很小，卻要讀檔時花掉大量時間或記憶體：讀檔就要拒收，不能卡住。
TEST(ModelFormat, RejectsModelsTooCostlyToRun) {
    auto b = tiny_model().b;
    const int32_t huge = 0x7fffffff;
    std::memcpy(&b[kL2Body], &huge, 4);  // 池化的 FH：2^31 − 1
    EXPECT_NE(error_of(b).find("1–1024"), std::string::npos) << error_of(b);

    Bytes m;  // 輸入 1024×1024×1024（1 GiB）＋ 一層 relu：只有 40 位元組
    m.raw("BXNN").put<uint32_t>(1).put<uint32_t>(1);
    m.put<int32_t>(1024).put<int32_t>(1024).put<int32_t>(1024).put<float>(0.1f).put<int32_t>(0);
    m.put<uint32_t>(5).put<uint32_t>(0);
    EXPECT_NE(error_of(m.b).find("太大"), std::string::npos) << error_of(m.b);

    Bytes c;  // 輸入 64×64×64，conv 64×64、64→1024、SAME：輸出不大，但乘加次數 = 4096 × 1024 × 64 × 64 × 64
    c.raw("BXNN").put<uint32_t>(1).put<uint32_t>(1);
    c.put<int32_t>(64).put<int32_t>(64).put<int32_t>(64).put<float>(0.1f).put<int32_t>(0);
    const size_t weights = size_t{1024} * 64 * 64 * 64;
    c.put<uint32_t>(1).put<uint32_t>(static_cast<uint32_t>(44 + 12 * 1024 + weights));
    for (int32_t v : {64, 64, 64, 1024, 1, 1, 1, -128, 127, 0}) c.put<int32_t>(v);
    c.put<float>(0.1f);
    for (int k = 0; k < 1024; ++k) c.put<int32_t>(1 << 30).put<int32_t>(0).put<int32_t>(0);
    c.b.resize(c.b.size() + weights, 0);
    EXPECT_NE(error_of(c.b).find("太大"), std::string::npos) << error_of(c.b);
}

TEST(TestImages, ParsesAndRejects) {
    Bytes t;
    t.raw("BXIN").put<uint32_t>(1).put<uint32_t>(2).put<int32_t>(1).put<int32_t>(1).put<int32_t>(2);
    t.put<uint8_t>(7).put<int8_t>(1).put<int8_t>(2).put<uint8_t>(3).put<int8_t>(-1).put<int8_t>(-2);
    const auto imgs = npu::parse_test_images(t.b);
    ASSERT_EQ(imgs.images.size(), 2u);
    EXPECT_EQ(imgs.labels[1], 3);
    EXPECT_EQ(imgs.images[1].at(0, 0, 0, 1), -2);
    t.b.pop_back();
    EXPECT_THROW(npu::parse_test_images(t.b), ModelError);
}

}  // namespace
