// 讀 scripts/gen_conv_vectors.py 產生的卷積向量（格式見它的開頭）。
// 功能模型、架構模型（test_conv_vectors.cpp）與 RTL（rtl/test_layer_compute.cpp）用同一份。
#pragma once

#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/tensor.h"

namespace bitexact::test {

struct ConvCase {
    npu::Tensor<int8_t> input, weights;
    std::vector<int32_t> bias;
    npu::ConvParams p;
    npu::Shape out_shape;
    std::vector<int32_t> acc;  // NumPy 算的答案
    std::vector<int8_t> out;
};

struct ConvReader {
    std::vector<unsigned char> d;
    size_t pos = 0;
    void need(size_t n) const {
        if (n > d.size() || pos > d.size() - n) throw std::runtime_error("檔案截斷");
    }
    template <typename T>
    T get() {
        need(sizeof(T));
        T v;
        std::memcpy(&v, d.data() + pos, sizeof v);  // 檔案和 x86 都是小端序
        pos += sizeof v;
        return v;
    }
    template <typename T>
    void fill(std::vector<T>& out, size_t n) {
        need(n * sizeof(T));  // 先查再配置：壞檔不會要一塊很大的記憶體
        out.resize(n);
        for (auto& v : out) v = get<T>();
    }
};

// 每一組呼叫一次 each(第幾組, 內容)。檔案不合格式丟 std::runtime_error，說明是第幾組。
inline void for_each_conv_case(const std::string& name, const char* magic, bool depthwise,
                               const std::function<void(uint32_t, const ConvCase&)>& each) {
    std::ifstream f(std::string(BITEXACT_VECTOR_DIR) + "/" + name, std::ios::binary);
    ConvReader r{std::vector<unsigned char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>())};
    if (r.d.size() < 12 || std::memcmp(r.d.data(), magic, 4) != 0)
        throw std::runtime_error(name + " 讀不到或不是這種檔案（scripts/gen_conv_vectors.py 產生）");
    r.pos = 4;
    if (r.get<uint32_t>() != 1u || r.get<uint32_t>() != 1000u) throw std::runtime_error(name + "：版本要是 1、組數要是 1000");
    for (uint32_t k = 0; k < 1000; ++k) {
        ConvCase c{npu::Tensor<int8_t>({1, 1, 1, 1}), npu::Tensor<int8_t>({1, 1, 1, 1}), {}, {}, {}, {}, {}};
        try {
            int32_t h[15];
            for (auto& v : h) v = r.get<int32_t>();
            for (int i = 0; i < 9; ++i)
                if (h[i] < 1 || h[i] > 4096) throw std::runtime_error("標頭不合理");
            const npu::Shape in{h[0], h[1], h[2], h[3]};
            const int fh = h[4], fw = h[5], cout = h[6];
            c.p.stride_h = h[7];
            c.p.stride_w = h[8];
            c.p.padding = h[9] ? npu::Padding::Same : npu::Padding::Valid;
            c.p.depth_multiplier = h[10];
            c.p.input_zero_point = h[11];
            c.p.output_zero_point = h[12];
            c.p.act_min = h[13];
            c.p.act_max = h[14];
            for (int i = 0; i < cout; ++i) {
                c.p.output_multiplier.push_back(r.get<int32_t>());
                c.p.output_shift.push_back(r.get<int32_t>());
                c.bias.push_back(r.get<int32_t>());
            }
            const npu::Shape ws = depthwise ? npu::Shape{1, fh, fw, cout} : npu::Shape{cout, fh, fw, in.c};
            c.out_shape = {in.n, npu::conv_output_size(in.h, fh, c.p.stride_h, c.p.padding),
                           npu::conv_output_size(in.w, fw, c.p.stride_w, c.p.padding), cout};
            if (c.out_shape.h < 1 || c.out_shape.w < 1) throw std::runtime_error("標頭不合理：輸出是空的");
            r.need(in.elements() + ws.elements());
            c.input = npu::Tensor<int8_t>(in);
            c.weights = npu::Tensor<int8_t>(ws);
            r.fill(c.input.data(), in.elements());
            r.fill(c.weights.data(), ws.elements());
            r.fill(c.acc, c.out_shape.elements());
            r.fill(c.out, c.out_shape.elements());
            each(k, c);
        } catch (const std::exception& e) {  // 檔案的問題，或 each 自己丟出來的（例如參數不合規格）
            throw std::runtime_error(name + " 第 " + std::to_string(k) + " 組：" + e.what());
        }
    }
    if (r.pos != r.d.size()) throw std::runtime_error(name + " 讀完之後還有剩");
}

}  // namespace bitexact::test
