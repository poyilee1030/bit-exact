// 池化、ReLU、全連接（Step 13）。照 docs/quant-spec.md 第 8 節（TFLite v2.16.1 的參考實作）。
#pragma once

#include <cstdint>
#include <vector>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/tensor.h"

namespace bitexact::npu {

struct PoolParams {
    int filter_h = 2;
    int filter_w = 2;
    int stride_h = 2;
    int stride_w = 2;
    Padding padding = Padding::Valid;
    int32_t act_min = -128;
    int32_t act_max = 127;
};

// 參數的檢查與輸出的幾何（功能模型與 NPU 的架構模型共用）。不合規格丟 std::invalid_argument。
struct PoolGeometry {
    int oh, ow, top, left;
};
PoolGeometry check_pool_args(const char* name, const Tensor<int8_t>& input, const PoolParams& p);
PoolGeometry check_pool_args(const char* name, const Shape& input, const PoolParams& p);  // 只看形狀（NHWC）
void check_relu_args(int32_t zero_point);
void check_fully_connected_args(const Tensor<int8_t>& input, const Tensor<int8_t>& weights,
                                const std::vector<int32_t>& bias, const ConvParams& p);
void check_fully_connected_args(const Shape& input, const Tensor<int8_t>& weights, const std::vector<int32_t>& bias,
                                const ConvParams& p);  // 只看形狀（NHWC）

// 第 8.1 節：輸入輸出同一組 scale／zero point，直接在 q 上做；padding 的位置不算在窗口裡。
Tensor<int8_t> max_pool(const Tensor<int8_t>& input, const PoolParams& p);
Tensor<int8_t> avg_pool(const Tensor<int8_t>& input, const PoolParams& p);

// 第 8.2 節：max(q, zero_point)。
Tensor<int8_t> relu(const Tensor<int8_t>& input, int32_t zero_point);

// 第 8.3 節：輸入每筆照 NHWC 攤平成 K 個；weights 的形狀是 [C_out, 1, 1, K]。輸出 [N, 1, 1, C_out]。
// 只用 ConvParams 裡的 zero point、output_multiplier／output_shift、act_min／act_max。
Tensor<int8_t> fully_connected(const Tensor<int8_t>& input, const Tensor<int8_t>& weights,
                               const std::vector<int32_t>& bias, const ConvParams& p, Tensor<int32_t>* acc = nullptr);

}  // namespace bitexact::npu
