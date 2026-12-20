// 切塊（Step 16）：緩衝區放不下整層時，把輸出切成「一組輸出通道 × 一段輸出列」的塊（docs/npu-spec.md 第 8 節）。
//
// 這裡只決定怎麼切（塊的大小、每一塊要哪些輸入列）；照塊去算、去搬是 mac_array.cpp 的事。
#pragma once

#include <cstdint>
#include <vector>

#include "bitexact/npu/mac_array.h"
#include "bitexact/npu/model.h"
#include "bitexact/npu/tensor.h"

namespace bitexact::npu {

// 一層在切塊時要知道的形狀與參數（規格 8.1）。全連接當成 1 × 1 × K 的輸入、1 × 1 × C_out 的輸出。
struct LayerGeometry {
    LayerType type = LayerType::Relu;
    int h = 1, w = 1, cin = 1;     // 輸入
    int oh = 1, ow = 1, cout = 1;  // 輸出
    int fh = 1, fw = 1;            // 濾波器（ReLU 是 1 × 1）
    int stride_h = 1, stride_w = 1;
    int pad_top = 0, pad_left = 0;
    int mult = 1;                  // depthwise 的 depth multiplier：一組的通道數要是它的倍數
};

// 一塊：輸出通道 [c0, c1) × 輸出列 [y0, y1)；要的輸入是圖裡的列 [iy0, iy1)、輸入通道 [ic0, ic1)。
struct Tile {
    int c0, c1, y0, y1;
    int iy0, iy1, ic0, ic1;
};

struct TilePlan {
    int c = 0;  // 一組的輸出通道數（規格 8.2 的 c）
    int r = 0;  // 一段的輸出列數（規格 8.2 的 r）
    int groups = 0, bands = 0;
    std::vector<Tile> tiles;  // 照規格 8.3 的順序：通道組在外、列帶在內
};

// 用真正的輸入檢查這一層的形狀與參數（和功能模型同一組檢查：不合丟 std::invalid_argument），
// 回傳切塊要的幾何。輸入要是 1 張（NPU 的暫存器沒有批次維度）。
LayerGeometry layer_geometry(const Layer& layer, const Tensor<int8_t>& input);

// 第 [y0, y1) 列輸出要用到的圖裡的輸入列 [iy0, iy1)（規格 8.1 的 halo）。
void input_rows(const LayerGeometry& g, int y0, int y1, int* iy0, int* iy1);

// 規格 8.2：選 c、r，列出所有的塊。連最小的塊都放不下丟 NpuError（NPU_ERR_TOO_LARGE）。
TilePlan plan_tiles(const LayerGeometry& g, const NpuConfig& cfg);

// 規格第 9 節：層紀錄裡參數以外的固定部分，與一組 c 個輸出通道的參數（12 × c + 權重）。
uint64_t record_header_bytes(LayerType type);
uint64_t group_param_bytes(const LayerGeometry& g, int c);

}  // namespace bitexact::npu
