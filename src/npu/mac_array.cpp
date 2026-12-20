#include "bitexact/npu/mac_array.h"

#include <algorithm>
#include <limits>
#include <sstream>
#include <stdexcept>

#include "bitexact/npu/quant.h"
#include "bitexact/npu/regs.h"

namespace bitexact::npu {

MacArray::MacArray(int n) : n_(n) {
    if (n < 1 || n > 64) throw std::invalid_argument("MacArray：N 要在 1–64");
}

// 規格 4.1、4.2。每個 PE 有兩個暫存器：往右傳的輸入 x、往下傳的部分和 psum，再加上
// 「這是第幾個向量」的標記（-1 = 空的）。每個週期先算出所有 PE 的新值，再一起換上：
// 和硬體一樣，PE(r, c) 這個週期看到的是鄰居「上一個週期」的值。
uint64_t MacArray::gemm(int P, int K, int M, const std::vector<int32_t>& X, const std::vector<int8_t>& W,
                        std::vector<int64_t>& acc, const std::function<void(const ArrayEvent&)>& trace) const {
    if (P < 1 || K < 1 || M < 1) throw std::invalid_argument("MacArray::gemm：P、K、M 要 ≥ 1");
    const auto P_ = static_cast<size_t>(P), K_ = static_cast<size_t>(K), M_ = static_cast<size_t>(M);
    if (X.size() != P_ * K_ || W.size() != K_ * M_ || acc.size() != P_ * M_)
        throw std::invalid_argument("MacArray::gemm：X、W、acc 的大小和 P、K、M 不符");
    const int n = n_;
    const auto N = static_cast<size_t>(n);
    const int tk = (K + n - 1) / n, tm = (M + n - 1) / n;
    auto emit = [&](ArrayEvent e) {
        if (trace) trace(e);
    };

    std::vector<int32_t> w(N * N);                     // 載進陣列的這一塊權重
    std::vector<int32_t> x_reg(N * N), x_new(N * N);    // 往右傳的輸入
    std::vector<int64_t> s_reg(N * N), s_new(N * N);    // 往下傳的部分和
    std::vector<int> tag_reg(N * N), tag_new(N * N);    // 這個 PE 手上是第幾個向量（-1 = 空）
    uint64_t t = 0;                                     // 這次矩陣乘法的週期
    for (int mt = 0; mt < tm; ++mt) {
        for (int kt = 0; kt < tk; ++kt) {
            // 1. 載入權重：週期 i 載第 i 列；超出 K 或 M 的位置是 0。
            for (int i = 0; i < n; ++i, ++t) {
                const int k = kt * n + i;
                for (int c = 0; c < n; ++c) {
                    const int m = mt * n + c;
                    w[static_cast<size_t>(i) * N + static_cast<size_t>(c)] =
                        (k < K && m < M) ? W[static_cast<size_t>(k) * M_ + static_cast<size_t>(m)] : 0;
                }
                emit({ArrayEvent::LoadRow, t, i, -1, -1});
            }
            // 2. 輸入流過、排空：P + 2N − 2 個週期。s = 這一塊的串流從哪個週期開始。
            std::fill(tag_reg.begin(), tag_reg.end(), -1);
            std::fill(s_reg.begin(), s_reg.end(), 0);
            std::fill(x_reg.begin(), x_reg.end(), 0);
            const uint64_t s = t;
            const uint64_t stream = static_cast<uint64_t>(P) + 2 * static_cast<uint64_t>(n) - 2;
            for (uint64_t step = 0; step < stream; ++step, ++t) {
                for (int r = 0; r < n; ++r) {
                    for (int c = 0; c < n; ++c) {
                        const size_t i = static_cast<size_t>(r) * N + static_cast<size_t>(c);
                        // 這個週期送進 PE(r, c) 的輸入：最左邊從外面送（第 r 列晚 r 個週期，就是 skew），
                        // 其他從左邊的 PE 上一個週期的暫存器來。
                        int tag;
                        int32_t xv;
                        if (c == 0) {
                            const auto p = static_cast<int64_t>(t - s) - r;  // 第 p 個向量在 s + p + r 進第 r 列
                            tag = (p >= 0 && p < P) ? static_cast<int>(p) : -1;
                            const int k = kt * n + r;
                            xv = (tag >= 0 && k < K) ? X[static_cast<size_t>(tag) * K_ + static_cast<size_t>(k)] : 0;
                        } else {
                            tag = tag_reg[i - 1];
                            xv = x_reg[i - 1];
                        }
                        // 部分和從上面的 PE 上一個週期來；第 0 列是 0。
                        const int64_t psum_in = r == 0 ? 0 : s_reg[i - N];
                        x_new[i] = xv;
                        tag_new[i] = tag;
                        s_new[i] = psum_in + int64_t{w[i]} * xv;
                        if (tag >= 0) emit({ArrayEvent::Mac, t, r, c, tag});
                    }
                }
                // 最下面一列交出結果：第 c 行、第 p 個向量（超出 M 的行不寫）。
                for (int c = 0; c < n; ++c) {
                    const size_t i = (N - 1) * N + static_cast<size_t>(c);
                    if (tag_new[i] < 0) continue;
                    const int m = mt * n + c;
                    if (m >= M) continue;
                    acc[static_cast<size_t>(tag_new[i]) * M_ + static_cast<size_t>(m)] += s_new[i];
                    emit({ArrayEvent::Output, t, -1, c, tag_new[i]});
                }
                x_reg.swap(x_new);
                s_reg.swap(s_new);
                tag_reg.swap(tag_new);
            }
        }
        // 3. 再量化：P 個週期，週期 j 處理輸出位置 p = j 的這 N 行（數值由呼叫者用 requantize 算）。
        for (int p = 0; p < P; ++p, ++t) emit({ArrayEvent::Requant, t, -1, -1, p});
    }
    return t;
}

namespace {

void add_compute(LayerStats* st, uint64_t cycles, uint64_t macs) {
    if (!st) return;
    st->compute_cycles += cycles;
    st->useful_macs += macs;
}

int32_t to_acc32(int64_t v, const char* layer) {
    if (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max())
        throw std::overflow_error(std::string(layer) + "：累加器超出 int32（docs/quant-spec.md 第 7.4 節）");
    return static_cast<int32_t>(v);
}

// conv2d 與 depthwise：規格第 3 節的對應（不真的展開 im2col；這裡為了清楚，先依 (p, k) 把 X 填好）。
Tensor<int8_t> conv_like(const Tensor<int8_t>& input, const Tensor<int8_t>& filter, const std::vector<int32_t>& bias,
                         const ConvParams& p, const NpuConfig& cfg, LayerStats* st, Tensor<int32_t>* acc_out,
                         bool depthwise) {
    const ConvGeometry g = check_conv_args(input, filter, bias, p, depthwise);
    const Shape& is = input.shape();
    const Shape& fs = filter.shape();
    const MacArray array(cfg.n);
    const Shape os{is.n, g.oh, g.ow, g.cout};
    Tensor<int8_t> out(os);
    Tensor<int32_t> acc_t(os);
    const int P = g.oh * g.ow;
    const auto P_ = static_cast<size_t>(P);
    // 輸入偏移單元（規格第 1 節）：座標 (iy, ix, ic) 的 x − zp；圖外是 0。
    auto x_at = [&](int n, int py, int px, int fy, int fx, int ic) -> int32_t {
        const int iy = py * p.stride_h - g.pad_top + fy, ix = px * p.stride_w - g.pad_left + fx;
        if (iy < 0 || iy >= is.h || ix < 0 || ix >= is.w) return 0;
        return int32_t{input.at(n, iy, ix, ic)} - p.input_zero_point;
    };
    const int groups = depthwise ? is.c : 1;                    // depthwise：每個輸入通道一次矩陣乘法
    const int K = depthwise ? fs.h * fs.w : fs.h * fs.w * is.c;
    const int M = depthwise ? p.depth_multiplier : g.cout;
    for (int n = 0; n < is.n; ++n) {
        for (int grp = 0; grp < groups; ++grp) {
            std::vector<int32_t> X(P_ * static_cast<size_t>(K));
            std::vector<int8_t> W(static_cast<size_t>(K) * static_cast<size_t>(M));
            std::vector<int64_t> acc(P_ * static_cast<size_t>(M));
            for (int py = 0; py < g.oh; ++py)
                for (int px = 0; px < g.ow; ++px) {
                    const auto pi = static_cast<size_t>(py * g.ow + px);
                    for (int fy = 0; fy < fs.h; ++fy)
                        for (int fx = 0; fx < fs.w; ++fx) {
                            if (depthwise) {
                                X[pi * static_cast<size_t>(K) + static_cast<size_t>(fy * fs.w + fx)] =
                                    x_at(n, py, px, fy, fx, grp);
                            } else {
                                for (int ic = 0; ic < is.c; ++ic)  // k = (fy × FW + fx) × C_in + ic
                                    X[pi * static_cast<size_t>(K) + static_cast<size_t>((fy * fs.w + fx) * is.c + ic)] =
                                        x_at(n, py, px, fy, fx, ic);
                            }
                        }
                }
            for (int m = 0; m < M; ++m) {
                const int oc = depthwise ? grp * M + m : m;  // depthwise：oc = ic × M + j
                for (int fy = 0; fy < fs.h; ++fy)
                    for (int fx = 0; fx < fs.w; ++fx) {
                        if (depthwise) {
                            W[static_cast<size_t>(fy * fs.w + fx) * static_cast<size_t>(M) + static_cast<size_t>(m)] =
                                filter.at(0, fy, fx, oc);
                        } else {
                            for (int ic = 0; ic < is.c; ++ic)
                                W[static_cast<size_t>((fy * fs.w + fx) * is.c + ic) * static_cast<size_t>(M) +
                                  static_cast<size_t>(m)] = filter.at(oc, fy, fx, ic);
                        }
                    }
                const int64_t b = bias.empty() ? 0 : bias[static_cast<size_t>(oc)];  // 累加器以 bias 為初值
                for (size_t pi = 0; pi < P_; ++pi) acc[pi * static_cast<size_t>(M) + static_cast<size_t>(m)] = b;
            }
            add_compute(st, array.gemm(P, K, M, X, W, acc),
                        static_cast<uint64_t>(P) * static_cast<uint64_t>(K) * static_cast<uint64_t>(M));
            for (int py = 0; py < g.oh; ++py)
                for (int px = 0; px < g.ow; ++px)
                    for (int m = 0; m < M; ++m) {
                        const int oc = depthwise ? grp * M + m : m;
                        const int32_t a = to_acc32(
                            acc[static_cast<size_t>(py * g.ow + px) * static_cast<size_t>(M) + static_cast<size_t>(m)],
                            "卷積");
                        acc_t.at(n, py, px, oc) = a;
                        out.at(n, py, px, oc) =
                            requantize(a, p.output_multiplier[static_cast<size_t>(oc)],
                                       p.output_shift[static_cast<size_t>(oc)], p.output_zero_point, p.act_min, p.act_max);
                    }
        }
    }
    if (acc_out) *acc_out = std::move(acc_t);
    return out;
}

// PPU（規格第 5 節）：N 條通道，一個週期對 N 個通道各處理窗口裡的一個位置。
template <bool kMax>
Tensor<int8_t> ppu_pool(const char* name, const Tensor<int8_t>& in, const PoolParams& p, const NpuConfig& cfg,
                        LayerStats* st) {
    const PoolGeometry g = check_pool_args(name, in, p);
    const Shape& is = in.shape();
    Tensor<int8_t> out(Shape{is.n, g.oh, g.ow, is.c});
    uint64_t cycles = 0;
    const int n_lanes = cfg.n;
    for (int n = 0; n < is.n; ++n)
        for (int oy = 0; oy < g.oh; ++oy)
            for (int ox = 0; ox < g.ow; ++ox)
                for (int c0 = 0; c0 < is.c; c0 += n_lanes) {
                    const int lanes = std::min(n_lanes, is.c - c0);
                    std::vector<int32_t> best(static_cast<size_t>(lanes), std::numeric_limits<int32_t>::min());
                    std::vector<int32_t> sum(static_cast<size_t>(lanes), 0);
                    int count = 0;
                    for (int fy = 0; fy < p.filter_h; ++fy)
                        for (int fx = 0; fx < p.filter_w; ++fx, ++cycles) {  // 圖外的位置也花一個週期
                            const int iy = oy * p.stride_h - g.top + fy, ix = ox * p.stride_w - g.left + fx;
                            if (iy < 0 || iy >= is.h || ix < 0 || ix >= is.w) continue;
                            ++count;
                            for (int l = 0; l < lanes; ++l) {
                                const int32_t v = in.at(n, iy, ix, c0 + l);
                                best[static_cast<size_t>(l)] = std::max(best[static_cast<size_t>(l)], v);
                                sum[static_cast<size_t>(l)] += v;
                            }
                        }
                    for (int l = 0; l < lanes; ++l) {
                        int32_t v;
                        if (kMax) {
                            v = best[static_cast<size_t>(l)];
                        } else {  // 規格 8.1：.5 遠離 0
                            const int32_t s = sum[static_cast<size_t>(l)];
                            v = s > 0 ? (s + count / 2) / count : (s - count / 2) / count;
                        }
                        out.at(n, oy, ox, c0 + l) = static_cast<int8_t>(std::clamp(v, p.act_min, p.act_max));
                    }
                }
    add_compute(st, cycles, 0);
    return out;
}

}  // namespace

Tensor<int8_t> cycle_conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter, const std::vector<int32_t>& bias,
                            const ConvParams& p, const NpuConfig& cfg, LayerStats* stats, Tensor<int32_t>* acc) {
    return conv_like(input, filter, bias, p, cfg, stats, acc, false);
}

Tensor<int8_t> cycle_depthwise_conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter,
                                      const std::vector<int32_t>& bias, const ConvParams& p, const NpuConfig& cfg,
                                      LayerStats* stats, Tensor<int32_t>* acc) {
    return conv_like(input, filter, bias, p, cfg, stats, acc, true);
}

Tensor<int8_t> cycle_fully_connected(const Tensor<int8_t>& input, const Tensor<int8_t>& weights,
                                     const std::vector<int32_t>& bias, const ConvParams& p, const NpuConfig& cfg,
                                     LayerStats* stats, Tensor<int32_t>* acc_out) {
    check_fully_connected_args(input, weights, bias, p);
    const Shape& is = input.shape();
    const int K = is.h * is.w * is.c, M = weights.shape().n;
    const auto K_ = static_cast<size_t>(K), M_ = static_cast<size_t>(M);
    const Shape os{is.n, 1, 1, M};
    Tensor<int8_t> out(os);
    Tensor<int32_t> acc_t(os);
    const MacArray array(cfg.n);
    std::vector<int8_t> W(K_ * M_);  // [K][M]：權重檔是 [C_out][K]，轉過來
    for (size_t m = 0; m < M_; ++m)
        for (size_t k = 0; k < K_; ++k) W[k * M_ + m] = weights.data()[m * K_ + k];
    for (int n = 0; n < is.n; ++n) {
        std::vector<int32_t> X(K_);  // P = 1：攤平的輸入（NHWC 的順序）
        for (size_t k = 0; k < K_; ++k)
            X[k] = int32_t{input.data()[static_cast<size_t>(n) * K_ + k]} - p.input_zero_point;
        std::vector<int64_t> acc(M_);
        for (size_t m = 0; m < M_; ++m) acc[m] = bias.empty() ? 0 : bias[m];
        add_compute(stats, array.gemm(1, K, M, X, W, acc), static_cast<uint64_t>(K) * static_cast<uint64_t>(M));
        for (int m = 0; m < M; ++m) {
            const int32_t a = to_acc32(acc[static_cast<size_t>(m)], "fully_connected");
            acc_t.at(n, 0, 0, m) = a;
            out.at(n, 0, 0, m) = requantize(a, p.output_multiplier[static_cast<size_t>(m)],
                                            p.output_shift[static_cast<size_t>(m)], p.output_zero_point, p.act_min,
                                            p.act_max);
        }
    }
    if (acc_out) *acc_out = std::move(acc_t);
    return out;
}

Tensor<int8_t> cycle_max_pool(const Tensor<int8_t>& input, const PoolParams& p, const NpuConfig& cfg,
                              LayerStats* stats) {
    return ppu_pool<true>("max_pool", input, p, cfg, stats);
}

Tensor<int8_t> cycle_avg_pool(const Tensor<int8_t>& input, const PoolParams& p, const NpuConfig& cfg,
                              LayerStats* stats) {
    return ppu_pool<false>("avg_pool", input, p, cfg, stats);
}

Tensor<int8_t> cycle_relu(const Tensor<int8_t>& input, int32_t zero_point, const NpuConfig& cfg, LayerStats* stats) {
    check_relu_args(zero_point);
    const Shape& is = input.shape();
    Tensor<int8_t> out(is);
    uint64_t cycles = 0;
    for (int n = 0; n < is.n; ++n)
        for (int y = 0; y < is.h; ++y)
            for (int x = 0; x < is.w; ++x)
                for (int c0 = 0; c0 < is.c; c0 += cfg.n, ++cycles)
                    for (int c = c0; c < std::min(is.c, c0 + cfg.n); ++c)
                        out.at(n, y, x, c) = static_cast<int8_t>(std::max<int32_t>(input.at(n, y, x, c), zero_point));
    add_compute(stats, cycles, 0);
    return out;
}

uint64_t layer_record_bytes(const Layer& L) {
    const Shape& ws = L.weights.shape();
    const uint64_t cout = static_cast<uint64_t>(L.conv.output_multiplier.size());
    switch (L.type) {
        case LayerType::Conv2d:
        case LayerType::Depthwise: return 8 + 44 + 12 * cout + ws.elements();
        case LayerType::MaxPool:
        case LayerType::AvgPool: return 8 + 28;
        case LayerType::Relu: return 8;
        case LayerType::FullyConnected: return 8 + 24 + 12 * cout + ws.elements();
    }
    return 8;
}

namespace {

// 規格 7.2 第 4 步：用真正的輸入檢查形狀與參數（和功能模型同一組檢查），算出這一層的輸出形狀。
Shape checked_output_shape(const Layer& L, const Tensor<int8_t>& input) {
    const Shape& is = input.shape();
    switch (L.type) {
        case LayerType::Conv2d:
        case LayerType::Depthwise: {
            const ConvGeometry g =
                check_conv_args(input, L.weights, L.bias, L.conv, L.type == LayerType::Depthwise);
            return Shape{is.n, g.oh, g.ow, g.cout};
        }
        case LayerType::MaxPool:
        case LayerType::AvgPool: {
            const PoolGeometry g = check_pool_args(layer_name(L.type), input, L.pool);
            return Shape{is.n, g.oh, g.ow, is.c};
        }
        case LayerType::Relu: check_relu_args(L.relu_zero_point); return is;
        case LayerType::FullyConnected:
            check_fully_connected_args(input, L.weights, L.bias, L.conv);
            return Shape{is.n, 1, 1, L.weights.shape().n};
    }
    return is;
}

}  // namespace

void check_fits(const Layer& L, const Tensor<int8_t>& input, const NpuConfig& cfg) {
    const Shape& in = input.shape();
    const Shape out = checked_output_shape(L, input);  // 不合丟 std::invalid_argument（先於第 5 步）
    auto fail = [&](const std::string& why) {
        throw NpuError(NPU_ERR_TOO_LARGE, std::string(layer_name(L.type)) + "：放不進緩衝區（規格第 8 節）：" + why);
    };
    if (in.elements() > cfg.ibuf) fail("輸入 " + std::to_string(in.elements()) + " 位元組 > IBUF " + std::to_string(cfg.ibuf));
    const bool mac = L.type == LayerType::Conv2d || L.type == LayerType::Depthwise ||
                     L.type == LayerType::FullyConnected;
    if (mac) {
        const uint64_t wbytes = L.weights.shape().elements() + 12 * L.conv.output_multiplier.size();
        if (wbytes > cfg.wbuf) fail("權重與參數 " + std::to_string(wbytes) + " 位元組 > WBUF " + std::to_string(cfg.wbuf));
        const uint64_t P = static_cast<uint64_t>(out.h) * static_cast<uint64_t>(out.w);
        if (P > static_cast<uint64_t>(cfg.acc_rows))
            fail("輸出位置 P = " + std::to_string(P) + " > 累加器 " + std::to_string(cfg.acc_rows) + " 列");
    }
    if (out.elements() > cfg.obuf)
        fail("輸出 " + std::to_string(out.elements()) + " 位元組 > OBUF " + std::to_string(cfg.obuf));
}

std::vector<LayerOutput> run_model_cycle(const Model& model, const Tensor<int8_t>& input, const NpuConfig& cfg,
                                         std::vector<LayerStats>* stats) {
    if (!(Shape{input.shape().n, model.input_shape().h, model.input_shape().w, model.input_shape().c} ==
          input.shape()) ||
        input.shape().n != 1)
        throw std::invalid_argument("run_model_cycle：輸入要是 1 張、形狀和模型相同");
    std::vector<LayerOutput> outs;
    if (stats) stats->clear();
    const Tensor<int8_t>* cur = &input;
    size_t i = 0;
    for (const Layer& L : model.layers()) {
        try {
            check_fits(L, *cur, cfg);
        } catch (const NpuError& e) {
            throw NpuError(e.code, "第 " + std::to_string(i) + " 層 " + e.what());
        }
        LayerStats st;
        LayerOutput o{Tensor<int8_t>(Shape{1, 1, 1, 1}), std::nullopt};
        Tensor<int32_t> acc(Shape{1, 1, 1, 1});
        switch (L.type) {
            case LayerType::Conv2d: o.out = cycle_conv2d(*cur, L.weights, L.bias, L.conv, cfg, &st, &acc); o.acc = acc; break;
            case LayerType::Depthwise:
                o.out = cycle_depthwise_conv2d(*cur, L.weights, L.bias, L.conv, cfg, &st, &acc);
                o.acc = acc;
                break;
            case LayerType::MaxPool: o.out = cycle_max_pool(*cur, L.pool, cfg, &st); break;
            case LayerType::AvgPool: o.out = cycle_avg_pool(*cur, L.pool, cfg, &st); break;
            case LayerType::Relu: o.out = cycle_relu(*cur, L.relu_zero_point, cfg, &st); break;
            case LayerType::FullyConnected:
                o.out = cycle_fully_connected(*cur, L.weights, L.bias, L.conv, cfg, &st, &acc);
                o.acc = acc;
                break;
        }
        // 規格第 9 節：啟動、讀紀錄、讀輸入、計算、寫輸出，彼此不重疊。
        const uint64_t rec = layer_record_bytes(L), in_b = cur->shape().elements(), out_b = o.out.shape().elements();
        st.total_cycles = kNpuStartCycles + dma_cycles(rec) + dma_cycles(in_b) + st.compute_cycles + dma_cycles(out_b);
        st.ext_bytes = rec + in_b + out_b;
        if (stats) stats->push_back(st);
        outs.push_back(std::move(o));
        cur = &outs.back().out;
        ++i;
    }
    return outs;
}

}  // namespace bitexact::npu
