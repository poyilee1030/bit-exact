// 量化參數與再量化（Step 11）。每一個函式都照 docs/quant-spec.md（TFLite v2.16.1，雙次捨入）。
#pragma once

#include <cstdint>
#include <vector>

namespace bitexact::npu {

// 一個張量的量化參數：r = scale × (q − zero_point)。
// scale 只有一個是 per-tensor；有 C 個是 per-channel（channel_axis 那一維的每個索引各一個）。
struct QuantParams {
    std::vector<float> scale;
    std::vector<int32_t> zero_point;
    int channel_axis = -1;  // per-tensor 時是 -1；權重的輸出通道是 0（形狀 [C_out, H, W, C_in]）
};

// 規格第 2 節：活化值（per-tensor、zero_point ∈ [-128, 127]）與權重（對稱、per-channel 有 channels 個）。
bool is_valid_activation(const QuantParams& q);
bool is_valid_weight(const QuantParams& q, int channels);

// 規格第 3.1 節：a × b ÷ 2^31 四捨五入，.5 往 +∞；只有 a == b == -2^31 時飽和成 2^31 - 1。
int32_t saturating_rounding_doubling_high_mul(int32_t a, int32_t b);
// 規格第 3.2 節：x ÷ 2^exponent 四捨五入，.5 遠離 0。exponent ∈ [0, 31]。
int32_t rounding_divide_by_pot(int32_t x, int exponent);
// 規格第 3 節的 MBQM：左移（溢位時夾住，第 3.3 節）→ SRDHM → RDBPOT。shift ∈ [-31, 30]。
int32_t multiply_by_quantized_multiplier(int32_t x, int32_t multiplier, int shift);
// 規格第 3.4 節：MBQM + output_zero_point，夾到 [act_min, act_max]。
int8_t requantize(int32_t acc, int32_t multiplier, int shift, int32_t output_zero_point,
                  int32_t act_min = -128, int32_t act_max = 127);

// 規格第 4 節：浮點比例 → 定點乘數與位移。
struct QuantizedMultiplier {
    int32_t multiplier = 0;
    int shift = 0;
    bool operator==(const QuantizedMultiplier&) const = default;
};
QuantizedMultiplier quantize_multiplier(double real_multiplier);

}  // namespace bitexact::npu
