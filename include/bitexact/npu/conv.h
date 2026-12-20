// 卷積與 depthwise 卷積（Step 12）。照 docs/quant-spec.md 第 7 節（TFLite v2.16.1 的參考實作）。
//
// 功能模型以清楚為先：直接照定義的四層迴圈，不做任何效能優化。
#pragma once

#include <cstdint>
#include <vector>

#include "bitexact/npu/tensor.h"

namespace bitexact::npu {

enum class Padding { Valid, Same };

struct ConvParams {
    int stride_h = 1;
    int stride_w = 1;
    Padding padding = Padding::Valid;
    int depth_multiplier = 1;  // 只有 depthwise 用
    int32_t input_zero_point = 0;
    int32_t output_zero_point = 0;
    std::vector<int32_t> output_multiplier;  // 每個輸出通道一個（quantize_multiplier 換算的 m）
    std::vector<int> output_shift;           // 每個輸出通道一個（s）
    int32_t act_min = -128;
    int32_t act_max = 127;
};

// 第 7.2 節：一個維度的輸出大小與前面（上方、左方）的 padding。
int conv_output_size(int in, int filter, int stride, Padding padding);
int conv_padding_before(int in, int filter, int stride, Padding padding);

// 參數的檢查與輸出的幾何（功能模型與 NPU 的架構模型共用，兩邊拒收同樣的東西）。
// 不合規格丟 std::invalid_argument。
struct ConvGeometry {
    int oh, ow, pad_top, pad_left, cout;
};
ConvGeometry check_conv_args(const Tensor<int8_t>& input, const Tensor<int8_t>& filter,
                             const std::vector<int32_t>& bias, const ConvParams& p, bool depthwise);
// 只看輸入的形狀（NHWC）：NPU 檢查層紀錄時還沒有輸入張量（Step 17）。
ConvGeometry check_conv_args(const Shape& input, const Tensor<int8_t>& filter, const std::vector<int32_t>& bias,
                             const ConvParams& p, bool depthwise);

// filter：[C_out, FH, FW, C_in]；bias：C_out 個或空的。acc 不是 nullptr 時，也輸出再量化之前的累加器
// （比對失敗時用來分辨是累加錯還是再量化錯）。形狀或參數不合規格丟 std::invalid_argument；
// 累加器超出 int32 丟 std::overflow_error（第 7.4 節）。
Tensor<int8_t> conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter, const std::vector<int32_t>& bias,
                      const ConvParams& p, Tensor<int32_t>* acc = nullptr);

// filter：[1, FH, FW, C_in × depth_multiplier]；輸出通道 oc = ic × depth_multiplier + j 只看輸入通道 ic。
Tensor<int8_t> depthwise_conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter,
                                const std::vector<int32_t>& bias, const ConvParams& p,
                                Tensor<int32_t>* acc = nullptr);

}  // namespace bitexact::npu
