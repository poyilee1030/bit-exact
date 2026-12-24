// 一個輸出元素是怎麼算出來的（Step 19）。見 explain.h。
#include "bitexact/npu/explain.h"

#include <cstdarg>
#include <cstdio>
#include <stdexcept>
#include <string>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/quant.h"

namespace bitexact::npu {
namespace {

// 印一行到 s。format 屬性讓編譯器照 printf 的規則檢查每一個呼叫的參數型別。
// 先量長度再寫，不截斷（池化的窗可能有幾十個值）。
__attribute__((format(printf, 2, 3))) void line(std::string& s, const char* fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    const int n = std::vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    std::string buf(static_cast<size_t>(n > 0 ? n : 0) + 1, '\0');
    std::vsnprintf(buf.data(), buf.size(), fmt, ap2);
    va_end(ap2);
    buf.resize(static_cast<size_t>(n > 0 ? n : 0));
    s += buf;
    s += '\n';
}

// 一個乘積項：輸入的座標與值、x − zp、權重、乘積、到這一項為止的累加。
void term(std::string& s, int k, int iy, int ix, int ic, int x, int zp, int w, long long& acc) {
    const long long prod = static_cast<long long>(w) * (x - zp);
    acc += prod;
    line(s, "  %3d  (%d, %d, %d)  %5d  %5d  %5d  %8lld  %10lld", k, iy, ix, ic, x, x - zp, w, prod, acc);
}

// bias 之後：累加器、再量化、加 zero point、夾住。和模型算出的值並列。
void finish(std::string& s, const Layer& L, int c, long long acc, const LayerOutput& got, int y, int x) {
    const ConvParams& p = L.conv;
    const auto cu = static_cast<size_t>(c);
    const int32_t bias = L.bias.empty() ? 0 : L.bias[cu];
    acc += bias;
    line(s, "  + bias %d → %lld", bias, acc);
    const auto a = static_cast<int32_t>(acc);
    if (got.acc)
        line(s, "  累加器 = %d（模型算的：%d）", a, got.acc->at(0, y, x, c));
    else
        line(s, "  累加器 = %d（模型沒有給累加器）", a);
    const int32_t m = p.output_multiplier[cu];
    const int sh = p.output_shift[cu];
    const int32_t scaled = multiply_by_quantized_multiplier(a, m, sh);
    line(s, "  × m（%d）、移 s（%d）位（multiply_by_quantized_multiplier）→ %d", m, sh, scaled);
    const long long z = static_cast<long long>(scaled) + p.output_zero_point;
    line(s, "  + 輸出 zero point %d → %lld", p.output_zero_point, z);
    const int8_t out = requantize(a, m, sh, p.output_zero_point, p.act_min, p.act_max);
    line(s, "  夾在 [%d, %d] → %d（模型算的：%d）", p.act_min, p.act_max, out, got.out.at(0, y, x, c));
}

}  // namespace

void check_element(const Shape& os, int y, int x, int c) {
    if (y < 0 || y >= os.h || x < 0 || x >= os.w || c < 0 || c >= os.c)
        throw std::out_of_range("座標 (" + std::to_string(y) + ", " + std::to_string(x) + ", " + std::to_string(c) +
                                ") 超出這一層的輸出 " + std::to_string(os.h) + "x" + std::to_string(os.w) + "x" +
                                std::to_string(os.c));
}

std::string explain_element(const Layer& L, int index, const Tensor<int8_t>& in, const LayerOutput& got, int y, int x,
                            int c) {
    check_element(got.out.shape(), y, x, c);
    const Shape& is = in.shape();
    std::string s;
    line(s, "第 %d 層 %s，輸出座標 (%d, %d, %d)", index, layer_name(L.type), y, x, c);
    long long acc = 0;
    int k = 0;
    if (L.type == LayerType::Conv2d || L.type == LayerType::Depthwise) {
        const ConvParams& p = L.conv;
        const Shape& fs = L.weights.shape();
        const int pad_top = conv_padding_before(is.h, fs.h, p.stride_h, p.padding);
        const int pad_left = conv_padding_before(is.w, fs.w, p.stride_w, p.padding);
        line(s, "  輸入 zero point %d；padding 的位置不加（等於填 zero point）", p.input_zero_point);
        line(s, "   項  輸入座標       x   x−zp      w      乘積        累加");
        for (int fy = 0; fy < fs.h; ++fy)
            for (int fx = 0; fx < fs.w; ++fx) {
                const int iy = y * p.stride_h - pad_top + fy, ix = x * p.stride_w - pad_left + fx;
                if (iy < 0 || iy >= is.h || ix < 0 || ix >= is.w) continue;
                if (L.type == LayerType::Depthwise) {
                    const int ic = c / p.depth_multiplier;
                    term(s, ++k, iy, ix, ic, in.at(0, iy, ix, ic), p.input_zero_point, L.weights.at(0, fy, fx, c), acc);
                } else {
                    for (int ic = 0; ic < is.c; ++ic)
                        term(s, ++k, iy, ix, ic, in.at(0, iy, ix, ic), p.input_zero_point,
                             L.weights.at(c, fy, fx, ic), acc);
                }
            }
        finish(s, L, c, acc, got, y, x);
    } else if (L.type == LayerType::FullyConnected) {
        const ConvParams& p = L.conv;
        const auto K = static_cast<size_t>(is.h) * static_cast<size_t>(is.w) * static_cast<size_t>(is.c);
        line(s, "  輸入 zero point %d；輸入攤平成 %zu 個值（NHWC 的順序）", p.input_zero_point, K);
        line(s, "   項  輸入座標       x   x−zp      w      乘積        累加");
        for (int iy = 0; iy < is.h; ++iy)
            for (int ix = 0; ix < is.w; ++ix)
                for (int ic = 0; ic < is.c; ++ic) {
                    const size_t i = (static_cast<size_t>(iy) * static_cast<size_t>(is.w) + static_cast<size_t>(ix)) *
                                         static_cast<size_t>(is.c) +
                                     static_cast<size_t>(ic);
                    const int w = L.weights.data()[static_cast<size_t>(c) * K + i];
                    term(s, ++k, iy, ix, ic, in.at(0, iy, ix, ic), p.input_zero_point, w, acc);
                }
        finish(s, L, c, acc, got, y, x);
    } else if (L.type == LayerType::Relu) {
        const int v = in.at(0, y, x, c);
        const int out = v > L.relu_zero_point ? v : L.relu_zero_point;
        line(s, "  輸入 %d；夾在輸入的 zero point %d（ReLU 的 0）", v, L.relu_zero_point);
        line(s, "  max(%d, %d) → %d（模型算的：%d）", v, L.relu_zero_point, out, got.out.at(0, y, x, c));
    } else {  // 池化
        const PoolParams& p = L.pool;
        const int pad_top = conv_padding_before(is.h, p.filter_h, p.stride_h, p.padding);
        const int pad_left = conv_padding_before(is.w, p.filter_w, p.stride_w, p.padding);
        std::string vals;
        int n = 0, best = -129;
        for (int fy = 0; fy < p.filter_h; ++fy)
            for (int fx = 0; fx < p.filter_w; ++fx) {
                const int iy = y * p.stride_h - pad_top + fy, ix = x * p.stride_w - pad_left + fx;
                if (iy < 0 || iy >= is.h || ix < 0 || ix >= is.w) continue;  // 池化的 padding 不算在窗內
                const int v = in.at(0, iy, ix, c);
                vals += (n++ ? ", " : "") + std::to_string(v);
                if (v > best) best = v;
            }
        line(s, "  窗內 %d 個值：%s", n, vals.c_str());
        if (L.type == LayerType::MaxPool) {
            const int out = best < p.act_min ? p.act_min : (best > p.act_max ? p.act_max : best);
            line(s, "  取最大 %d、夾在 [%d, %d] → %d（模型算的：%d）", best, p.act_min, p.act_max, out,
                 got.out.at(0, y, x, c));
        } else {  // 平均的捨入照 docs/quant-spec.md 第 8 節，這裡只列出模型的值
            line(s, "  取平均（四捨五入）、夾在 [%d, %d] → 模型算的：%d", p.act_min, p.act_max, got.out.at(0, y, x, c));
        }
    }
    return s;
}

}  // namespace bitexact::npu
