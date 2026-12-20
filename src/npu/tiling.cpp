#include "bitexact/npu/tiling.h"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/layers.h"
#include "bitexact/npu/regs.h"

namespace bitexact::npu {

LayerGeometry layer_geometry(const Layer& L, const Tensor<int8_t>& input) {
    const Shape& is = input.shape();
    if (is.n != 1)
        throw std::invalid_argument(std::string(layer_name(L.type)) + "：NPU 一次只算 1 張（暫存器沒有批次維度）");
    LayerGeometry g;
    g.type = L.type;
    g.h = is.h;
    g.w = is.w;
    g.cin = is.c;
    switch (L.type) {
        case LayerType::Conv2d:
        case LayerType::Depthwise: {
            const bool dw = L.type == LayerType::Depthwise;
            const ConvGeometry cg = check_conv_args(input, L.weights, L.bias, L.conv, dw);
            g.oh = cg.oh;
            g.ow = cg.ow;
            g.cout = cg.cout;
            g.fh = L.weights.shape().h;
            g.fw = L.weights.shape().w;
            g.stride_h = L.conv.stride_h;
            g.stride_w = L.conv.stride_w;
            g.pad_top = cg.pad_top;
            g.pad_left = cg.pad_left;
            g.mult = dw ? L.conv.depth_multiplier : 1;
            break;
        }
        case LayerType::MaxPool:
        case LayerType::AvgPool: {
            const PoolGeometry pg = check_pool_args(layer_name(L.type), input, L.pool);
            g.oh = pg.oh;
            g.ow = pg.ow;
            g.cout = is.c;
            g.fh = L.pool.filter_h;
            g.fw = L.pool.filter_w;
            g.stride_h = L.pool.stride_h;
            g.stride_w = L.pool.stride_w;
            g.pad_top = pg.top;
            g.pad_left = pg.left;
            break;
        }
        case LayerType::Relu:
            check_relu_args(L.relu_zero_point);
            g.oh = is.h;
            g.ow = is.w;
            g.cout = is.c;
            break;
        case LayerType::FullyConnected:
            check_fully_connected_args(input, L.weights, L.bias, L.conv);
            g.h = g.w = 1;  // 輸入攤平成 1 × 1 × K
            g.cin = is.h * is.w * is.c;
            g.cout = L.weights.shape().n;
            break;
    }
    return g;
}

void input_rows(const LayerGeometry& g, int y0, int y1, int* iy0, int* iy1) {
    // 第 y 列輸出的窗口從輸入列 y × stride − pad_top 開始、有 FH 列；圖外（padding）的列不搬。
    *iy0 = std::max(0, y0 * g.stride_h - g.pad_top);
    *iy1 = std::max(*iy0, std::min(g.h, (y1 - 1) * g.stride_h - g.pad_top + g.fh));
}

uint64_t record_header_bytes(LayerType type) {
    switch (type) {
        case LayerType::Conv2d:
        case LayerType::Depthwise: return 44;
        case LayerType::FullyConnected: return 24;
        case LayerType::MaxPool:
        case LayerType::AvgPool: return 28;
        case LayerType::Relu: return 0;
    }
    return 0;
}

uint64_t group_param_bytes(const LayerGeometry& g, int c) {
    const auto c_ = static_cast<uint64_t>(c);
    switch (g.type) {
        case LayerType::Conv2d: return c_ * (static_cast<uint64_t>(g.fh) * static_cast<uint64_t>(g.fw) *
                                                 static_cast<uint64_t>(g.cin) + 12);
        case LayerType::Depthwise: return c_ * (static_cast<uint64_t>(g.fh) * static_cast<uint64_t>(g.fw) + 12);
        case LayerType::FullyConnected: return c_ * (static_cast<uint64_t>(g.cin) + 12);
        default: return 0;
    }
}

namespace {

bool is_mac(LayerType t) {
    return t == LayerType::Conv2d || t == LayerType::Depthwise || t == LayerType::FullyConnected;
}

// 一組 c 個輸出通道用到的輸入通道數（規格 8.1）。
int input_channels(const LayerGeometry& g, int c) {
    if (g.type == LayerType::Conv2d || g.type == LayerType::FullyConnected) return g.cin;
    if (g.type == LayerType::Depthwise) return c / g.mult;
    return c;
}

// 規格 8.1 的表：c 個通道、r 列放不進時說出原因，放得進回傳空字串。
std::string why_not(const LayerGeometry& g, int c, int r, const NpuConfig& cfg) {
    const uint64_t wbytes = group_param_bytes(g, c);
    if (wbytes > cfg.wbuf) return "權重與參數 " + std::to_string(wbytes) + " 位元組 > WBUF " + std::to_string(cfg.wbuf);
    const int rin = std::min(g.h, (r - 1) * g.stride_h + g.fh);  // halo：r 列輸出要的輸入列數
    const uint64_t in = static_cast<uint64_t>(rin) * static_cast<uint64_t>(g.w) *
                        static_cast<uint64_t>(input_channels(g, c));
    if (in > cfg.ibuf) return "輸入 " + std::to_string(in) + " 位元組 > IBUF " + std::to_string(cfg.ibuf);
    const uint64_t out = static_cast<uint64_t>(r) * static_cast<uint64_t>(g.ow) * static_cast<uint64_t>(c);
    if (out > cfg.obuf) return "輸出 " + std::to_string(out) + " 位元組 > OBUF " + std::to_string(cfg.obuf);
    if (is_mac(g.type) && static_cast<uint64_t>(r) * static_cast<uint64_t>(g.ow) > static_cast<uint64_t>(cfg.acc_rows))
        return "輸出位置 " + std::to_string(r * g.ow) + " > 累加器 " + std::to_string(cfg.acc_rows) + " 列";
    return {};
}

}  // namespace

TilePlan plan_tiles(const LayerGeometry& g, const NpuConfig& cfg) {
    const int u = g.type == LayerType::Depthwise ? g.mult : 1;  // depthwise：一組是 M 的倍數
    TilePlan plan;
    // 規格 8.2 第 1 步：c 從 C_out 往下，取第一個「1 列放得進」的。權重的大小隨 c 遞增，
    // 所以這也是權重放得進 WBUF 的最大 c。
    for (int c = g.cout; c >= u; c -= u) {
        if (!why_not(g, c, 1, cfg).empty()) continue;
        plan.c = c;
        break;
    }
    if (plan.c == 0)
        throw NpuError(NPU_ERR_TOO_LARGE, std::string(layer_name(g.type)) +
                                              "：切到最小的塊仍放不進緩衝區（規格 8.2）：" + why_not(g, u, 1, cfg));
    // 第 2 步：這個 c 下最大的 r。
    plan.r = 1;
    while (plan.r < g.oh && why_not(g, plan.c, plan.r + 1, cfg).empty()) ++plan.r;
    // 第 3 步：通道組在外、列帶在內。
    for (int c0 = 0; c0 < g.cout; c0 += plan.c) {
        const int c1 = std::min(g.cout, c0 + plan.c);
        int ic0 = 0, ic1 = g.cin;
        if (g.type == LayerType::Depthwise) {
            ic0 = c0 / g.mult;
            ic1 = c1 / g.mult;
        } else if (!is_mac(g.type)) {
            ic0 = c0;
            ic1 = c1;
        }
        for (int y0 = 0; y0 < g.oh; y0 += plan.r) {
            Tile t{c0, c1, y0, std::min(g.oh, y0 + plan.r), 0, 0, ic0, ic1};
            input_rows(g, t.y0, t.y1, &t.iy0, &t.iy1);
            plan.tiles.push_back(t);
        }
        ++plan.groups;
    }
    plan.bands = (g.oh + plan.r - 1) / plan.r;
    return plan;
}

}  // namespace bitexact::npu
