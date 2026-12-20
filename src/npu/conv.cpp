#include "bitexact/npu/conv.h"

#include <limits>
#include <stdexcept>
#include <string>

#include "bitexact/npu/quant.h"

namespace bitexact::npu {

int conv_output_size(int in, int filter, int stride, Padding padding) {
    if (padding == Padding::Same) return (in + stride - 1) / stride;
    return (in + stride - filter) / stride;  // VALID；in < filter 時 ≤ 0（呼叫端檢查）
}

int conv_padding_before(int in, int filter, int stride, Padding padding) {
    if (padding == Padding::Valid) return 0;
    const int total = (conv_output_size(in, filter, stride, padding) - 1) * stride + filter - in;
    return total > 0 ? total / 2 : 0;  // 多的一格在後面（下方、右方）
}

ConvGeometry check_conv_args(const Tensor<int8_t>& input, const Tensor<int8_t>& filter,
                             const std::vector<int32_t>& bias, const ConvParams& p, bool depthwise) {
    if (input.layout() != Layout::NHWC) throw std::invalid_argument("卷積：輸入與濾波器都要是 NHWC");
    return check_conv_args(input.shape(), filter, bias, p, depthwise);
}

ConvGeometry check_conv_args(const Shape& is, const Tensor<int8_t>& filter, const std::vector<int32_t>& bias,
                             const ConvParams& p, bool depthwise) {
    const Shape& fs = filter.shape();
    const int cout = depthwise ? fs.c : fs.n;
    auto fail = [](const char* why) { throw std::invalid_argument(std::string("卷積：") + why); };
    if (filter.layout() != Layout::NHWC) fail("輸入與濾波器都要是 NHWC");
    if (depthwise) {
        if (p.depth_multiplier < 1) fail("depth_multiplier 要 ≥ 1");
        if (fs.n != 1 || fs.c != is.c * p.depth_multiplier) fail("depthwise 的濾波器要是 [1, FH, FW, C_in × M]");
    } else if (fs.c != is.c) {
        fail("濾波器的輸入通道數和輸入不同");
    }
    if (!bias.empty() && bias.size() != static_cast<size_t>(cout)) fail("bias 要有 C_out 個（或沒有）");
    if (p.output_multiplier.size() != static_cast<size_t>(cout) || p.output_shift.size() != static_cast<size_t>(cout))
        fail("每個輸出通道要有一組 (m, s)");
    if (p.stride_h < 1 || p.stride_w < 1) fail("stride 要 ≥ 1");
    if (p.input_zero_point < -128 || p.input_zero_point > 127 || p.output_zero_point < -128 ||
        p.output_zero_point > 127)
        fail("zero point 要在 int8 的範圍");
    // 再量化的參數也在迴圈之前檢查：參數錯誤一律是 invalid_argument，不會先撞上累加器溢位。
    if (p.act_min < -128 || p.act_max > 127 || p.act_min > p.act_max) fail("要 -128 ≤ act_min ≤ act_max ≤ 127");
    for (int sh : p.output_shift)
        if (sh < -31 || sh > 30) fail("output_shift 要在 [-31, 30]");
    for (int8_t v : filter.data())
        if (v == -128) fail("權重是對稱的 int8，不能有 -128（規格 7.1）");
    const int oh = conv_output_size(is.h, fs.h, p.stride_h, p.padding);
    const int ow = conv_output_size(is.w, fs.w, p.stride_w, p.padding);
    if (oh < 1 || ow < 1) fail("輸出是空的（VALID 時濾波器比輸入大）");
    return ConvGeometry{oh, ow, conv_padding_before(is.h, fs.h, p.stride_h, p.padding),
                        conv_padding_before(is.w, fs.w, p.stride_w, p.padding), cout};
}

namespace {

// 卷積與 depthwise 共用的迴圈。濾波器的取值方式不同，用 depthwise 這個旗標分開。
Tensor<int8_t> run(const Tensor<int8_t>& input, const Tensor<int8_t>& filter, const std::vector<int32_t>& bias,
                   const ConvParams& p, Tensor<int32_t>* acc_out, bool depthwise) {
    const Shape& is = input.shape();
    const Shape& fs = filter.shape();
    const ConvGeometry g = check_conv_args(input, filter, bias, p, depthwise);
    const int oh = g.oh, ow = g.ow, pad_top = g.pad_top, pad_left = g.pad_left, cout = g.cout;

    const Shape os{is.n, oh, ow, cout};
    Tensor<int8_t> out(os);
    if (acc_out) *acc_out = Tensor<int32_t>(os);
    for (int n = 0; n < os.n; ++n) {
        for (int oy = 0; oy < oh; ++oy) {
            for (int ox = 0; ox < ow; ++ox) {
                for (int oc = 0; oc < cout; ++oc) {
                    // 64 位元累加：最後的值超出 int32 時是錯誤（規格 7.4），不讓溢位悄悄發生。
                    int64_t acc = 0;
                    for (int fy = 0; fy < fs.h; ++fy) {
                        const int iy = oy * p.stride_h - pad_top + fy;
                        for (int fx = 0; fx < fs.w; ++fx) {
                            const int ix = ox * p.stride_w - pad_left + fx;
                            // padding 的位置不加任何東西：等於填輸入的 zero point（減掉之後是 0）。
                            if (iy < 0 || iy >= is.h || ix < 0 || ix >= is.w) continue;
                            if (depthwise) {
                                const int ic = oc / p.depth_multiplier;  // oc = ic × M + j
                                acc += int64_t{filter.at(0, fy, fx, oc)} *
                                       (int64_t{input.at(n, iy, ix, ic)} - p.input_zero_point);
                            } else {
                                for (int ic = 0; ic < is.c; ++ic)
                                    acc += int64_t{filter.at(oc, fy, fx, ic)} *
                                           (int64_t{input.at(n, iy, ix, ic)} - p.input_zero_point);
                            }
                        }
                    }
                    if (!bias.empty()) acc += bias[static_cast<size_t>(oc)];
                    if (acc < std::numeric_limits<int32_t>::min() || acc > std::numeric_limits<int32_t>::max())
                        throw std::overflow_error("卷積：累加器超出 int32（docs/quant-spec.md 第 7.4 節）");
                    const auto a = static_cast<int32_t>(acc);
                    if (acc_out) acc_out->at(n, oy, ox, oc) = a;
                    out.at(n, oy, ox, oc) =
                        requantize(a, p.output_multiplier[static_cast<size_t>(oc)],
                                   p.output_shift[static_cast<size_t>(oc)], p.output_zero_point, p.act_min, p.act_max);
                }
            }
        }
    }
    return out;
}

}  // namespace

Tensor<int8_t> conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter, const std::vector<int32_t>& bias,
                      const ConvParams& p, Tensor<int32_t>* acc) {
    return run(input, filter, bias, p, acc, false);
}

Tensor<int8_t> depthwise_conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter,
                                const std::vector<int32_t>& bias, const ConvParams& p, Tensor<int32_t>* acc) {
    return run(input, filter, bias, p, acc, true);
}

}  // namespace bitexact::npu
