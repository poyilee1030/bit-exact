#include "bitexact/npu/quant.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace bitexact::npu {

namespace {
constexpr int32_t kInt32Min = std::numeric_limits<int32_t>::min();
constexpr int32_t kInt32Max = std::numeric_limits<int32_t>::max();

bool good_scale(float s) { return std::isfinite(s) && s > 0.0f; }
}  // namespace

bool is_valid_activation(const QuantParams& q) {
    return q.channel_axis == -1 && q.scale.size() == 1 && q.zero_point.size() == 1 && good_scale(q.scale[0]) &&
           q.zero_point[0] >= -128 && q.zero_point[0] <= 127;
}

bool is_valid_weight(const QuantParams& q, int channels) {
    if (channels < 1 || q.scale.empty()) return false;
    const bool per_tensor = q.channel_axis == -1 && q.scale.size() == 1;
    const bool per_channel = q.channel_axis == 0 && q.scale.size() == static_cast<size_t>(channels);
    if (!(per_tensor || per_channel) || q.zero_point.size() != q.scale.size()) return false;
    return std::all_of(q.scale.begin(), q.scale.end(), good_scale) &&
           std::all_of(q.zero_point.begin(), q.zero_point.end(), [](int32_t z) { return z == 0; });
}

int32_t saturating_rounding_doubling_high_mul(int32_t a, int32_t b) {
    if (a == kInt32Min && b == kInt32Min) return kInt32Max;  // (-1) × (-1) = 1 放不進 Q31
    const int64_t ab = static_cast<int64_t>(a) * b;
    const int64_t nudge = ab >= 0 ? (int64_t{1} << 30) : 1 - (int64_t{1} << 30);
    // C++ 的整數除法向 0 截斷（C++11 起有定義）：規格的 ÷ 就是這個，不能換成 >> 31（那是向下取整）。
    return static_cast<int32_t>((ab + nudge) / (int64_t{1} << 31));
}

int32_t rounding_divide_by_pot(int32_t x, int exponent) {
    // 規格的範圍之外：移位量 ≥ 32 在 C++ 是未定義行為。gemmlowp 用 assert，這裡一律檢查。
    if (exponent < 0 || exponent > 31) throw std::invalid_argument("RDBPOT：exponent 要在 [0, 31]");
    const int32_t mask = static_cast<int32_t>((int64_t{1} << exponent) - 1);
    const int32_t remainder = x & mask;
    const int32_t threshold = (mask >> 1) + (x < 0 ? 1 : 0);
    // 有號數的 >> 在 C++20 規定是算術右移（保留符號），和規格一樣。
    return (x >> exponent) + (remainder > threshold ? 1 : 0);
}

int32_t multiply_by_quantized_multiplier(int32_t x, int32_t multiplier, int shift) {
    if (shift < -31 || shift > 30) throw std::invalid_argument("MBQM：shift 要在 [-31, 30]");
    const int left = shift > 0 ? shift : 0;
    const int right = shift > 0 ? 0 : -shift;
    // 規格第 3.3 節：用 64 位元左移再夾住（TFLite 的 int32 乘法在這裡會溢位，是未定義行為）。
    const int64_t shifted = std::clamp<int64_t>(static_cast<int64_t>(x) * (int64_t{1} << left), kInt32Min, kInt32Max);
    return rounding_divide_by_pot(saturating_rounding_doubling_high_mul(static_cast<int32_t>(shifted), multiplier),
                                  right);
}

int8_t requantize(int32_t acc, int32_t multiplier, int shift, int32_t output_zero_point, int32_t act_min,
                  int32_t act_max) {
    if (act_min < -128 || act_max > 127 || act_min > act_max)
        throw std::invalid_argument("requantize：要 -128 ≤ act_min ≤ act_max ≤ 127");
    // 用 64 位元加零點：MBQM 可以接近 2^31。
    const int64_t v = int64_t{multiply_by_quantized_multiplier(acc, multiplier, shift)} + output_zero_point;
    return static_cast<int8_t>(std::clamp<int64_t>(v, act_min, act_max));
}

QuantizedMultiplier quantize_multiplier(double real_multiplier) {
    if (!std::isfinite(real_multiplier) || real_multiplier < 0.0)
        throw std::invalid_argument("quantize_multiplier：比例要是有限的非負數");
    if (real_multiplier == 0.0) return {0, 0};
    int shift = 0;
    const double q = std::frexp(real_multiplier, &shift);  // real = q × 2^shift，q ∈ [0.5, 1)
    auto q_fixed = static_cast<int64_t>(std::round(q * static_cast<double>(int64_t{1} << 31)));  // .5 遠離 0
    if (q_fixed == (int64_t{1} << 31)) {  // 進位到 2^31：放不進 int32
        q_fixed /= 2;
        ++shift;
    }
    if (shift < -31) return {0, 0};  // 太小：當成 0（規格第 4 節）
    if (shift > 30) return {kInt32Max, 30};  // 太大：夾住，MBQM 的位移才在 [-31, 30]（規格第 4 節）
    return {static_cast<int32_t>(q_fixed), shift};
}

}  // namespace bitexact::npu
