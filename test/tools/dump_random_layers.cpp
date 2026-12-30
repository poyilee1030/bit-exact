// 把第 29 章的隨機層（test/random_layer.h）寫成檔案，給模擬器以外的平台當題目（Step 46：QEMU；Phase 12：Linux 驅動）。
//
// 用法：dump_random_layers <輸出檔> <幾層> [第一個種子，預設 1]
// 只出題目，不附答案：答案由 scripts/random_layers.py 用 NumPy 另外算。這裡是 C++，和要測的模型是同一份程式。
// 附上的只有架構模型的週期數（時間不是 NumPy 算得出來的）與溢不溢位。
//
// 格式（全部小端序）：
//   "BXRL"、u32 版本 1、u32 層數、u32 有沒有答案（這支程式寫 0）
//   每一層：12 個 32 位元整數（種子、in_h、in_w、in_c、in_zp、out_h、out_w、out_c、週期、溢位、紀錄的位元組數、輸入的位元組數），
//           接著紀錄（規格 7.1，直接放進 RAM 就能用）、輸入；有答案時再接輸出。
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../random_layer.h"

namespace {
namespace npu = bitexact::npu;
using Bytes = std::vector<uint8_t>;
constexpr int kScaleOne = 0x3F800000;  // 輸出 scale 1.0f：NPU 的整數運算用不到，但格式規定要是正數

void put(Bytes& b, int64_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(static_cast<uint64_t>(v) >> (8 * i)));
}

// 層的內容，照 docs/model-format.md：參數在前，後面是 weight_buffer（每個通道的乘數、位移、bias，然後權重）。
Bytes record(const npu::Layer& L, const npu::Shape& in) {
    Bytes body;
    const auto same = [](npu::Padding p) { return p == npu::Padding::Same ? 1 : 0; };
    const npu::ConvParams& p = L.conv;
    switch (L.type) {
        case npu::LayerType::Conv2d:
        case npu::LayerType::Depthwise: {
            const bool dw = L.type == npu::LayerType::Depthwise;
            for (int v : {L.weights.shape().h, L.weights.shape().w, in.c, dw ? p.depth_multiplier : L.weights.shape().n, p.stride_h, p.stride_w,
                          same(p.padding), p.act_min, p.act_max, p.output_zero_point, kScaleOne})
                put(body, v);
            break;
        }
        case npu::LayerType::MaxPool:
        case npu::LayerType::AvgPool:
            for (int v : {L.pool.filter_h, L.pool.filter_w, L.pool.stride_h, L.pool.stride_w, same(L.pool.padding), L.pool.act_min, L.pool.act_max})
                put(body, v);
            break;
        case npu::LayerType::Relu: break;
        case npu::LayerType::FullyConnected:
            for (int v : {in.h * in.w * in.c, L.weights.shape().n, p.act_min, p.act_max, p.output_zero_point, kScaleOne}) put(body, v);
            break;
    }
    const Bytes params = npu::weight_buffer(L);
    body.insert(body.end(), params.begin(), params.end());
    Bytes r;
    put(r, static_cast<int64_t>(L.type));
    put(r, static_cast<int64_t>(body.size()));
    r.insert(r.end(), body.begin(), body.end());
    return r;
}

Bytes one_layer(uint64_t seed) {
    const bitexact::test::RandomLayer r = bitexact::test::LayerGenerator(seed).next();
    const npu::LayerGeometry& g = r.geometry;
    npu::LayerStats st;
    bool overflow = false;
    try {
        npu::run_layer_cycle(r.layer, r.input, npu::NpuConfig{}, &st);
    } catch (const std::overflow_error&) {  // 時間不受溢位影響（規格 7.2）：拿 bias 全 0 的同一層來量
        overflow = true;
        npu::Layer calm = r.layer;
        std::fill(calm.bias.begin(), calm.bias.end(), 0);
        npu::run_layer_cycle(calm, r.input, npu::NpuConfig{}, &st);
    }
    const int zp = r.layer.type == npu::LayerType::Relu ? r.layer.relu_zero_point : r.layer.conv.input_zero_point;
    const npu::Shape in = r.input.shape();
    const Bytes rec = record(r.layer, in);
    Bytes b;
    for (int64_t v : {static_cast<int64_t>(seed), int64_t{in.h}, int64_t{in.w}, int64_t{in.c}, int64_t{zp}, int64_t{g.oh}, int64_t{g.ow}, int64_t{g.cout},
                      static_cast<int64_t>(st.total_cycles), int64_t{overflow}, static_cast<int64_t>(rec.size()), static_cast<int64_t>(r.input.data().size())})
        put(b, v);
    b.insert(b.end(), rec.begin(), rec.end());
    for (int8_t v : r.input.data()) b.push_back(static_cast<uint8_t>(v));
    return b;
}
}  // namespace

int main(int argc, char** argv) try {
    if (argc < 3 || argc > 4) throw std::invalid_argument("用法：dump_random_layers <輸出檔> <幾層> [第一個種子]");
    const int count = std::stoi(argv[2]), first = argc == 4 ? std::stoi(argv[3]) : 1;
    if (count < 1 || first < 0) throw std::invalid_argument("層數要是正整數，種子不能是負的");
    Bytes out{'B', 'X', 'R', 'L'};
    put(out, 1), put(out, count), put(out, 0);
    for (int i = 0; i < count; ++i) {
        const Bytes b = one_layer(static_cast<uint64_t>(first) + static_cast<uint64_t>(i));
        out.insert(out.end(), b.begin(), b.end());
    }
    std::ofstream f(argv[1], std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!f.flush()) throw std::runtime_error(std::string("寫不進 ") + argv[1]);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "dump_random_layers：" << e.what() << "\n";
    return 2;
}
