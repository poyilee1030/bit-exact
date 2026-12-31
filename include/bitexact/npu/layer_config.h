// 一層的形狀 → RTL 的設定（Step 24）。
//
// 硬體裡沒有乘法器算位址：每一種「往前走一步」要加多少，先在這裡算好，RTL 只做加法（rtl/addr_gen.sv）。
// 真的晶片多半也這樣分工：驅動程式或前端的小控制器算一次，資料通路每個週期用。
#pragma once

#include <cstdint>
#include <vector>

#include "bitexact/npu/model.h"
#include "bitexact/npu/tiling.h"

namespace bitexact::npu {

// 欄位的名字和 rtl/npu_core.sv 的接腳相同。位址是在緩衝區裡的位移，RTL 只留低 13 位元，所以可以是負的。
struct LayerConfig {
    int dim_p = 1, dim_k = 1, dim_m = 1;  // 一次矩陣乘法的大小（規格第 3 節）
    int groups = 1;                       // 做幾次：depthwise 是 C_in
    int in_h = 1, in_w = 1, out_w = 1;
    int filter_w = 1;
    int filter_c = 1;  // 窗口的一格要走幾個 k
    int stride_h = 1, stride_w = 1;
    int first_iy = 0, first_ix = 0;      // 第 0 個窗口左上角的座標
    int64_t first_org = 0;               // 它在 IBUF 的位址
    int64_t pixel_step = 1, row_step = 1;  // 往右一格、往下一格
    int64_t org_dx = 1, org_dy = 1;        // 窗口往右、往下一步
    int weights_at = 0;                  // WBUF：前面是每個通道 12 位元組的 m、s、bias
    int weight_dk = 1, weight_dm = 1;    // k、m 加 1，權重的位址加多少
    int out_channels = 1;
    int in_zp = 0, out_zp = 0, act_min = -128, act_max = 127;

    // 池化與 ReLU（rtl/ppu.sv）。ReLU 就是 1×1 的最大池化，下限是 zero point。
    bool use_ppu = false, average = false;
    int filter_h = 1, out_h = 1;

    // 三次搬運各幾個位元組（規格第 9 節；rtl/dma.sv）。
    int record_bytes = 8, header_bytes = 8;  // 整筆層紀錄；其中參數之前的部分不存進 WBUF
    int in_bytes = 1;                        // 只搬用得到的列（規格 8.1 的 r_in）
    int in_whole = 1;                        // 整個輸入張量：DMA 視窗檢查的是它（規格 7.2）
    int out_bytes = 1;
};

// 六種層都可以。整層要放得進緩衝區（plan_tiles 只有一塊），由呼叫者先檢查。
LayerConfig layer_config(const Layer& layer, const LayerGeometry& g);

// WBUF 的內容：每個輸出通道的 (m, s, bias) 各 4 位元組、小端序，後面接權重（和層紀錄的順序相同）。
// 池化與 ReLU 沒有參數，是空的。
std::vector<uint8_t> weight_buffer(const Layer& layer);

}  // namespace bitexact::npu
