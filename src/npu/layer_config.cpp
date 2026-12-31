#include "bitexact/npu/layer_config.h"

#include <algorithm>

namespace bitexact::npu {

LayerConfig layer_config(const Layer& L, const LayerGeometry& g) {
    const bool dw = L.type == LayerType::Depthwise, fc = L.type == LayerType::FullyConnected;
    const bool mac = dw || fc || L.type == LayerType::Conv2d;
    LayerConfig c;
    if (mac) {  // 池化、ReLU 不用陣列：留 1（它們的輸出位置可以比累加器的列數多，放不進 dim_p 的接腳）
        c.dim_p = g.oh * g.ow;
        c.dim_k = g.fh * g.fw * (dw ? 1 : g.cin);  // 全連接的幾何是 1 × 1 × K 的輸入、1 × 1 的濾波器
        c.dim_m = dw ? g.mult : g.cout;
        c.groups = dw ? g.cin : 1;
    }
    c.in_h = g.h;
    c.in_w = g.w;
    c.out_w = g.ow;
    c.filter_w = g.fw;
    c.filter_c = dw ? 1 : g.cin;
    // stride 比圖還大時輸出只有一格，永遠不會走這一步：夾住，免得超出接腳的寬度。
    c.stride_h = std::min(g.stride_h, 1024);
    c.stride_w = std::min(g.stride_w, 1024);
    c.first_iy = -g.pad_top;
    c.first_ix = -g.pad_left;
    c.pixel_step = g.cin;
    c.row_step = int64_t{g.w} * g.cin;
    c.first_org = c.first_iy * c.row_step + c.first_ix * c.pixel_step;
    c.org_dx = c.stride_w * c.pixel_step;
    c.org_dy = c.stride_h * c.row_step;
    c.weights_at = 12 * g.cout;
    c.weight_dk = dw ? g.cout : 1;       // depthwise 的權重是 [FH][FW][C_out]：下一個 k 隔 C_out 個
    c.weight_dm = dw ? 1 : c.dim_k;      // 其他是 [C_out][FH][FW][C_in]：下一個通道隔 K 個
    c.out_channels = g.cout;
    c.filter_h = g.fh;
    c.out_h = g.oh;
    c.use_ppu = !mac;
    c.average = L.type == LayerType::AvgPool;
    if (mac) {
        c.in_zp = L.conv.input_zero_point;
        c.out_zp = L.conv.output_zero_point;
        c.act_min = L.conv.act_min;
        c.act_max = L.conv.act_max;
    } else if (L.type == LayerType::Relu) {
        c.act_min = L.relu_zero_point;  // max(q, zero point)，上限是 int8 的 127
    } else {
        c.act_min = L.pool.act_min;
        c.act_max = L.pool.act_max;
    }
    int iy0 = 0, iy1 = 0;
    input_rows(g, 0, g.oh, &iy0, &iy1);  // 只有一塊時 iy0 一定是 0
    c.in_bytes = iy1 * g.w * g.cin;
    c.in_whole = g.h * g.w * g.cin;
    c.out_bytes = g.oh * g.ow * g.cout;
    c.header_bytes = static_cast<int>(8 + record_header_bytes(g.type));
    c.record_bytes = c.header_bytes + static_cast<int>(group_param_bytes(g, g.cout));
    return c;
}

std::vector<uint8_t> weight_buffer(const Layer& L) {
    std::vector<uint8_t> bytes;
    if (L.conv.output_multiplier.empty()) return bytes;  // 池化、ReLU
    const auto word = [&](int32_t v) {
        for (unsigned i = 0; i < 4; ++i) bytes.push_back(static_cast<uint8_t>(static_cast<uint32_t>(v) >> (8 * i)));
    };
    for (size_t c = 0; c < L.conv.output_multiplier.size(); ++c) {
        word(L.conv.output_multiplier[c]);
        word(L.conv.output_shift[c]);
        word(L.bias.empty() ? 0 : L.bias[c]);
    }
    for (int8_t w : L.weights.data()) bytes.push_back(static_cast<uint8_t>(w));
    return bytes;
}

}  // namespace bitexact::npu
