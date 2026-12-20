#include "bitexact/npu/layers.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

#include "bitexact/npu/quant.h"

namespace bitexact::npu {

namespace {

[[noreturn]] void fail(const char* layer, const char* why) {
    throw std::invalid_argument(std::string(layer) + "：" + why);
}

void check_act(const char* layer, int32_t act_min, int32_t act_max) {
    if (act_min < -128 || act_max > 127 || act_min > act_max) fail(layer, "要 -128 ≤ act_min ≤ act_max ≤ 127");
}

}  // namespace

PoolGeometry check_pool_args(const char* name, const Tensor<int8_t>& in, const PoolParams& p) {
    if (in.layout() != Layout::NHWC) fail(name, "輸入要是 NHWC");
    return check_pool_args(name, in.shape(), p);
}

PoolGeometry check_pool_args(const char* name, const Shape& is, const PoolParams& p) {
    if (p.filter_h < 1 || p.filter_w < 1) fail(name, "濾波器要 ≥ 1");
    if (p.stride_h < 1 || p.stride_w < 1) fail(name, "stride 要 ≥ 1");
    check_act(name, p.act_min, p.act_max);
    const int oh = conv_output_size(is.h, p.filter_h, p.stride_h, p.padding);
    const int ow = conv_output_size(is.w, p.filter_w, p.stride_w, p.padding);
    if (oh < 1 || ow < 1) fail(name, "輸出是空的（VALID 時濾波器比輸入大）");
    return PoolGeometry{oh, ow, conv_padding_before(is.h, p.filter_h, p.stride_h, p.padding),
                        conv_padding_before(is.w, p.filter_w, p.stride_w, p.padding)};
}

void check_relu_args(int32_t zero_point) {
    if (zero_point < -128 || zero_point > 127) fail("relu", "zero point 要在 int8 的範圍");
}

void check_fully_connected_args(const Tensor<int8_t>& input, const Tensor<int8_t>& weights,
                                const std::vector<int32_t>& bias, const ConvParams& p) {
    if (input.layout() != Layout::NHWC) fail("fully_connected", "要是 NHWC");
    check_fully_connected_args(input.shape(), weights, bias, p);
}

void check_fully_connected_args(const Shape& is, const Tensor<int8_t>& weights, const std::vector<int32_t>& bias,
                                const ConvParams& p) {
    const Shape& ws = weights.shape();
    const int k = is.h * is.w * is.c;
    const int cout = ws.n;
    if (weights.layout() != Layout::NHWC) fail("fully_connected", "要是 NHWC");
    if (ws.h != 1 || ws.w != 1 || ws.c != k) fail("fully_connected", "權重要是 [C_out, 1, 1, K]，K = H × W × C");
    if (!bias.empty() && bias.size() != static_cast<size_t>(cout)) fail("fully_connected", "bias 要有 C_out 個（或沒有）");
    if (p.output_multiplier.size() != static_cast<size_t>(cout) || p.output_shift.size() != static_cast<size_t>(cout))
        fail("fully_connected", "每個輸出通道要有一組 (m, s)");
    if (p.input_zero_point < -128 || p.input_zero_point > 127 || p.output_zero_point < -128 ||
        p.output_zero_point > 127)
        fail("fully_connected", "zero point 要在 int8 的範圍");
    check_act("fully_connected", p.act_min, p.act_max);
    for (int sh : p.output_shift)
        if (sh < -31 || sh > 30) fail("fully_connected", "output_shift 要在 [-31, 30]");
    for (int8_t v : weights.data())
        if (v == -128) fail("fully_connected", "權重是對稱的 int8，不能有 -128");
}

namespace {

// max_pool 與 avg_pool 共用：走過每個窗口裡、圖裡的點（padding 的位置不算），交給 reduce 算出一個值。
template <typename Reduce>
Tensor<int8_t> pool(const char* name, const Tensor<int8_t>& in, const PoolParams& p, Reduce reduce) {
    const Shape& is = in.shape();
    const PoolGeometry g = check_pool_args(name, in, p);
    const int oh = g.oh, ow = g.ow, top = g.top, left = g.left;
    Tensor<int8_t> out(Shape{is.n, oh, ow, is.c});
    for (int n = 0; n < is.n; ++n)
        for (int oy = 0; oy < oh; ++oy)
            for (int ox = 0; ox < ow; ++ox)
                for (int c = 0; c < is.c; ++c) {
                    std::vector<int32_t> window;
                    for (int fy = 0; fy < p.filter_h; ++fy)
                        for (int fx = 0; fx < p.filter_w; ++fx) {
                            const int iy = oy * p.stride_h - top + fy, ix = ox * p.stride_w - left + fx;
                            if (iy >= 0 && iy < is.h && ix >= 0 && ix < is.w) window.push_back(in.at(n, iy, ix, c));
                        }
                    // SAME 的輸出大小保證每個窗口至少有一個圖裡的點（count ≥ 1）。
                    out.at(n, oy, ox, c) = static_cast<int8_t>(std::clamp(reduce(window), p.act_min, p.act_max));
                }
    return out;
}

}  // namespace

Tensor<int8_t> max_pool(const Tensor<int8_t>& input, const PoolParams& p) {
    return pool("max_pool", input, p,
                [](const std::vector<int32_t>& w) { return *std::max_element(w.begin(), w.end()); });
}

Tensor<int8_t> avg_pool(const Tensor<int8_t>& input, const PoolParams& p) {
    return pool("avg_pool", input, p, [](const std::vector<int32_t>& w) {
        int32_t sum = 0;  // 原始的 q 相加（不減 zero point）：最多 FH × FW × 128，int32 放得下
        for (int32_t v : w) sum += v;
        const auto count = static_cast<int32_t>(w.size());
        // .5 遠離 0；C++ 的 / 向 0 截斷（規格 8.1）。
        return sum > 0 ? (sum + count / 2) / count : (sum - count / 2) / count;
    });
}

Tensor<int8_t> relu(const Tensor<int8_t>& input, int32_t zero_point) {
    check_relu_args(zero_point);
    Tensor<int8_t> out = input;
    for (int8_t& v : out.data()) v = static_cast<int8_t>(std::max<int32_t>(v, zero_point));
    return out;
}

Tensor<int8_t> fully_connected(const Tensor<int8_t>& input, const Tensor<int8_t>& weights,
                               const std::vector<int32_t>& bias, const ConvParams& p, Tensor<int32_t>* acc_out) {
    const Shape& is = input.shape();
    const Shape& ws = weights.shape();
    const int k = is.h * is.w * is.c;
    const int cout = ws.n;
    check_fully_connected_args(input, weights, bias, p);

    const Shape os{is.n, 1, 1, cout};
    Tensor<int8_t> out(os);
    if (acc_out) *acc_out = Tensor<int32_t>(os);
    const auto ku = static_cast<size_t>(k);
    for (int n = 0; n < is.n; ++n) {
        const int8_t* x = input.data().data() + static_cast<size_t>(n) * ku;  // NHWC：一筆的 K 個值相鄰
        for (int oc = 0; oc < cout; ++oc) {
            const int8_t* w = weights.data().data() + static_cast<size_t>(oc) * ku;
            int64_t acc = 0;
            for (size_t i = 0; i < ku; ++i) acc += int64_t{w[i]} * (int64_t{x[i]} - p.input_zero_point);
            if (!bias.empty()) acc += bias[static_cast<size_t>(oc)];
            if (acc < std::numeric_limits<int32_t>::min() || acc > std::numeric_limits<int32_t>::max())
                throw std::overflow_error("fully_connected：累加器超出 int32");
            const auto a = static_cast<int32_t>(acc);
            if (acc_out) acc_out->at(n, 0, 0, oc) = a;
            out.at(n, 0, 0, oc) = requantize(a, p.output_multiplier[static_cast<size_t>(oc)],
                                             p.output_shift[static_cast<size_t>(oc)], p.output_zero_point, p.act_min,
                                             p.act_max);
        }
    }
    return out;
}

}  // namespace bitexact::npu
