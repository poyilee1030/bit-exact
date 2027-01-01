#include "bitexact/npu/mac_array.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <sstream>
#include <stdexcept>

#include "bitexact/npu/dma.h"
#include "bitexact/npu/quant.h"
#include "bitexact/npu/regs.h"
#include "bitexact/npu/tiling.h"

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
                        if (tag >= 0) emit({ArrayEvent::Mac, t, r, c, tag, s_new[i]});
                    }
                }
                // 最下面一列交出結果：第 c 行、第 p 個向量（超出 M 的行不寫）。
                for (int c = 0; c < n; ++c) {
                    const size_t i = (N - 1) * N + static_cast<size_t>(c);
                    if (tag_new[i] < 0) continue;
                    const int m = mt * n + c;
                    if (m >= M) continue;
                    acc[static_cast<size_t>(tag_new[i]) * M_ + static_cast<size_t>(m)] += s_new[i];
                    emit({ArrayEvent::Output, t, -1, c, tag_new[i], s_new[i]});
                }
                x_reg.swap(x_new);
                s_reg.swap(s_new);
                tag_reg.swap(tag_new);
            }
        }
        // 3. 再量化：週期 j 把輸出位置 p = j 的這 N 行送進管線，kRequantStages 個週期之後 int8 才出來、寫進 OBUF
        //    （數值由呼叫者用 requantize 算）。最後一個值走完管線，下一塊才開始載入。pipe[i] = 第 i 排正反器裡是第幾個位置。
        int pipe[kRequantStages];
        std::fill(std::begin(pipe), std::end(pipe), -1);
        for (int p = 0, written = 0; written < P; ++p, ++t) {
            if (p < P) emit({ArrayEvent::Requant, t, -1, -1, p});
            if (pipe[kRequantStages - 1] >= 0) {
                emit({ArrayEvent::Write, t, -1, -1, pipe[kRequantStages - 1]});
                ++written;
            }
            std::copy_backward(std::begin(pipe), std::end(pipe) - 1, std::end(pipe));
            pipe[0] = p < P ? p : -1;
        }
    }
    return t;
}

namespace {

int32_t to_acc32(int64_t v, const char* layer) {
    if (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max())
        throw std::overflow_error(std::string(layer) + "：累加器超出 int32（docs/quant-spec.md 第 7.4 節）");
    return static_cast<int32_t>(v);
}

// 一層照塊算（規格第 8、9 節）。數值的每一步都從 IBUF 讀輸入：IBUF 在塊之間不清掉，
// 所以要是某一塊少搬了一列（halo 算錯），讀到的就是上一塊留下的資料，結果會錯，不會當掉。
class TiledLayer {
  public:
    TiledLayer(const Layer& L, const Tensor<int8_t>& input, const NpuConfig& cfg)
        : L_(L), input_(input), cfg_(cfg), g_(layer_geometry(L, input)), plan_(plan_tiles(g_, cfg)),
          array_(cfg.n), ibuf_(largest_tile_input(), 0),
          out_(L.type == LayerType::FullyConnected ? Shape{1, 1, 1, g_.cout} : Shape{1, g_.oh, g_.ow, g_.cout}),
          acc_(out_.shape()) {}

    Tensor<int8_t> run(LayerStats* stats, Tensor<int32_t>* acc_out) {
        bool first = true, loaded = false;
        // 規格 8.3：只有 conv2d 與全連接（每組都用全部的輸入通道）而且只有一段列帶時，輸入只搬一次。
        // 其他情況每一塊都搬，即使兩段要的輸入列剛好一樣（圖比濾波器矮時會夾成同一段）。
        const bool reuse_input =
            (L_.type == LayerType::Conv2d || L_.type == LayerType::FullyConnected) && plan_.bands == 1;
        int group = -1;
        for (const Tile& t : plan_.tiles) {
            const int c = t.c1 - t.c0;
            if (t.c0 != group) {  // 這組的權重與 m、s、bias；第一組和層紀錄的標頭一起搬
                move(DmaKind::Record, (first ? 8 + record_header_bytes(g_.type) : 0) + group_param_bytes(g_, c));
                group = t.c0;
                first = false;
            }
            if (!loaded || !reuse_input) {
                load(t);
                loaded = true;
            }
            compute(t);
            const int rows = t.y1 - t.y0;
            move(DmaKind::Output, static_cast<uint64_t>(rows) * static_cast<uint64_t>(g_.ow) * static_cast<uint64_t>(c));
        }
        if (stats) {
            const DmaStats& d = dma_.stats();
            stats->compute_cycles = compute_;
            stats->useful_macs = macs_;
            stats->transfer_cycles = d.beats;
            stats->wait_cycles = kNpuStartCycles + 16 * d.transfers;
            stats->total_cycles = compute_ + stats->transfer_cycles + stats->wait_cycles;
            stats->ext_bytes = d.total_bytes();
            stats->tiles = plan_.tiles.size();
            stats->phases = std::move(phases_);
        }
        if (acc_out) *acc_out = std::move(acc_);
        return std::move(out_);
    }

  private:
    // 搬一次，同時記下離上一次搬運隔了多久（BusPhase）。
    void move(DmaKind kind, uint64_t n) {
        const uint64_t cycles = dma_.move(kind, n), beats = (n + 7) / 8;
        const uint64_t since_last = phases_.empty() ? kNpuStartCycles + compute_ : compute_ - compute_seen_;
        phases_.push_back({since_last + (cycles - beats), n, kind == DmaKind::Output});
        compute_seen_ = compute_;
    }

    // IBUF 只配置最大的一塊要的大小（不超過 cfg.ibuf）：--npu-buffers 給到 16 MiB 時，不必每層都配置那麼大。
    size_t largest_tile_input() const {
        size_t most = 0;
        for (const Tile& t : plan_.tiles)
            most = std::max(most, static_cast<size_t>(t.iy1 - t.iy0) * static_cast<size_t>(g_.w) *
                                      static_cast<size_t>(t.ic1 - t.ic0));
        return std::min(most, cfg_.ibuf);
    }

    bool mac() const {
        return L_.type == LayerType::Conv2d || L_.type == LayerType::Depthwise || L_.type == LayerType::FullyConnected;
    }

    // DMA：把這塊要的輸入列（只有這組的輸入通道）搬進 IBUF 的開頭，排成 [列][x][通道]。
    void load(const Tile& t) {
        const bool fc = L_.type == LayerType::FullyConnected;  // 全連接：輸入攤平成 1 × 1 × K（NHWC 的順序）
        size_t k = 0;
        for (int iy = t.iy0; iy < t.iy1; ++iy)
            for (int ix = 0; ix < g_.w; ++ix)
                for (int ic = t.ic0; ic < t.ic1; ++ic, ++k)
                    ibuf_.at(k) = fc ? input_.data()[static_cast<size_t>(ic)] : input_.at(0, iy, ix, ic);
        move(DmaKind::Input, k);
    }

    // 從 IBUF 讀圖裡的 (iy, ix, ic)。超出配置範圍的位址讀到 0。
    int32_t ibuf_at(const Tile& t, int iy, int ix, int ic) const {
        const int64_t idx = (static_cast<int64_t>(iy - t.iy0) * g_.w + ix) * (t.ic1 - t.ic0) + (ic - t.ic0);
        return idx >= 0 && idx < static_cast<int64_t>(ibuf_.size()) ? ibuf_[static_cast<size_t>(idx)] : 0;
    }

    void compute(const Tile& t) {
        switch (L_.type) {
            case LayerType::Conv2d:
            case LayerType::Depthwise:
            case LayerType::FullyConnected: compute_mac(t); break;
            case LayerType::MaxPool: compute_pool<true>(t); break;
            case LayerType::AvgPool: compute_pool<false>(t); break;
            case LayerType::Relu: compute_relu(t); break;
        }
        if (!mac()) compute_ += kPoolStages;  // 最後一格讀進來之後，還要一個週期才寫完
    }

    // 一次矩陣乘法（規格第 3 節）：輸出位置 = 這段的列 × OW；X 由輸入偏移單元從 IBUF 讀（圖外送 0）。
    void gemm_and_write(const Tile& t, int K, int M, const std::vector<int32_t>& X, const std::vector<int8_t>& W,
                        const std::vector<int>& ocs) {
        const ConvParams& p = L_.conv;
        const int P = (t.y1 - t.y0) * g_.ow;
        const auto M_ = static_cast<size_t>(M);
        std::vector<int64_t> acc(static_cast<size_t>(P) * M_);
        for (size_t pi = 0; pi < static_cast<size_t>(P); ++pi)
            for (size_t m = 0; m < M_; ++m)  // 累加器以 bias 為初值
                acc[pi * M_ + m] = L_.bias.empty() ? 0 : L_.bias[static_cast<size_t>(ocs[m])];
        compute_ += array_.gemm(P, K, M, X, W, acc);
        macs_ += static_cast<uint64_t>(P) * static_cast<uint64_t>(K) * static_cast<uint64_t>(M);
        for (int pi = 0; pi < P; ++pi) {
            const int oy = t.y0 + pi / g_.ow, ox = pi % g_.ow;
            for (size_t m = 0; m < M_; ++m) {
                const int oc = ocs[m];
                const int32_t a = to_acc32(acc[static_cast<size_t>(pi) * M_ + m], layer_name(L_.type));
                acc_.at(0, oy, ox, oc) = a;
                out_.at(0, oy, ox, oc) = requantize(a, p.output_multiplier[static_cast<size_t>(oc)],
                                                    p.output_shift[static_cast<size_t>(oc)], p.output_zero_point,
                                                    p.act_min, p.act_max);
            }
        }
    }

    void compute_mac(const Tile& t) {
        const ConvParams& p = L_.conv;
        const int rows = t.y1 - t.y0, P = rows * g_.ow;
        const auto P_ = static_cast<size_t>(P);
        if (L_.type == LayerType::FullyConnected) {
            const int K = g_.cin, M = t.c1 - t.c0;
            std::vector<int32_t> X(static_cast<size_t>(K));
            for (int k = 0; k < K; ++k) X[static_cast<size_t>(k)] = ibuf_at(t, 0, 0, k) - p.input_zero_point;
            std::vector<int8_t> W(static_cast<size_t>(K) * static_cast<size_t>(M));
            std::vector<int> ocs(static_cast<size_t>(M));
            for (int m = 0; m < M; ++m) {
                ocs[static_cast<size_t>(m)] = t.c0 + m;
                for (int k = 0; k < K; ++k)  // 權重檔是 [C_out][K]，轉成 W[k][m]
                    W[static_cast<size_t>(k) * static_cast<size_t>(M) + static_cast<size_t>(m)] =
                        L_.weights.data()[static_cast<size_t>(t.c0 + m) * static_cast<size_t>(K) + static_cast<size_t>(k)];
            }
            gemm_and_write(t, K, M, X, W, ocs);
            return;
        }
        // 輸入偏移單元：輸出位置 (oy, ox) 的窗口裡第 (fy, fx) 個、通道 ic 的 x − zp；圖外是 0。
        auto x_at = [&](int pi, int fy, int fx, int ic) -> int32_t {
            const int oy = t.y0 + pi / g_.ow, ox = pi % g_.ow;
            const int iy = oy * g_.stride_h - g_.pad_top + fy, ix = ox * g_.stride_w - g_.pad_left + fx;
            if (iy < 0 || iy >= g_.h || ix < 0 || ix >= g_.w) return 0;
            return ibuf_at(t, iy, ix, ic) - p.input_zero_point;
        };
        const int fh = g_.fh, fw = g_.fw;
        if (L_.type == LayerType::Conv2d) {  // 一次：K = FH × FW × C_in，k = (fy × FW + fx) × C_in + ic
            const int K = fh * fw * g_.cin, M = t.c1 - t.c0;
            const auto K_ = static_cast<size_t>(K), M_ = static_cast<size_t>(M);
            std::vector<int32_t> X(P_ * K_);
            for (size_t pi = 0; pi < P_; ++pi)
                for (int fy = 0; fy < fh; ++fy)
                    for (int fx = 0; fx < fw; ++fx)
                        for (int ic = 0; ic < g_.cin; ++ic)
                            X[pi * K_ + static_cast<size_t>((fy * fw + fx) * g_.cin + ic)] =
                                x_at(static_cast<int>(pi), fy, fx, ic);
            std::vector<int8_t> W(K_ * M_);
            std::vector<int> ocs(M_);
            for (int m = 0; m < M; ++m) {
                ocs[static_cast<size_t>(m)] = t.c0 + m;
                for (int fy = 0; fy < fh; ++fy)
                    for (int fx = 0; fx < fw; ++fx)
                        for (int ic = 0; ic < g_.cin; ++ic)
                            W[static_cast<size_t>((fy * fw + fx) * g_.cin + ic) * M_ + static_cast<size_t>(m)] =
                                L_.weights.at(t.c0 + m, fy, fx, ic);
            }
            gemm_and_write(t, K, M, X, W, ocs);
            return;
        }
        // depthwise：這組的每個輸入通道各一次，K = FH × FW、M = depth multiplier，oc = ic × M + j。
        const int K = fh * fw, M = g_.mult;
        const auto K_ = static_cast<size_t>(K), M_ = static_cast<size_t>(M);
        for (int ic = t.ic0; ic < t.ic1; ++ic) {
            std::vector<int32_t> X(P_ * K_);
            for (size_t pi = 0; pi < P_; ++pi)
                for (int fy = 0; fy < fh; ++fy)
                    for (int fx = 0; fx < fw; ++fx)
                        X[pi * K_ + static_cast<size_t>(fy * fw + fx)] = x_at(static_cast<int>(pi), fy, fx, ic);
            std::vector<int8_t> W(K_ * M_);
            std::vector<int> ocs(M_);
            for (int j = 0; j < M; ++j) {
                ocs[static_cast<size_t>(j)] = ic * M + j;
                for (int fy = 0; fy < fh; ++fy)
                    for (int fx = 0; fx < fw; ++fx)
                        W[static_cast<size_t>(fy * fw + fx) * M_ + static_cast<size_t>(j)] = L_.weights.at(0, fy, fx, ic * M + j);
            }
            gemm_and_write(t, K, M, X, W, ocs);
        }
    }

    // PPU（規格第 5 節）：N 條通道，一個週期對 N 個通道各處理窗口裡的一個位置（圖外的位置也花一個週期）。
    template <bool kMax>
    void compute_pool(const Tile& t) {
        const PoolParams& p = L_.pool;
        for (int oy = t.y0; oy < t.y1; ++oy)
            for (int ox = 0; ox < g_.ow; ++ox)
                for (int c0 = t.c0; c0 < t.c1; c0 += cfg_.n) {
                    const int lanes = std::min(cfg_.n, t.c1 - c0);
                    std::vector<int32_t> best(static_cast<size_t>(lanes), std::numeric_limits<int32_t>::min());
                    std::vector<int32_t> sum(static_cast<size_t>(lanes), 0);
                    int count = 0;
                    for (int fy = 0; fy < g_.fh; ++fy)
                        for (int fx = 0; fx < g_.fw; ++fx, ++compute_) {
                            const int iy = oy * g_.stride_h - g_.pad_top + fy, ix = ox * g_.stride_w - g_.pad_left + fx;
                            if (iy < 0 || iy >= g_.h || ix < 0 || ix >= g_.w) continue;
                            ++count;
                            for (int l = 0; l < lanes; ++l) {
                                const int32_t v = ibuf_at(t, iy, ix, c0 + l);
                                best[static_cast<size_t>(l)] = std::max(best[static_cast<size_t>(l)], v);
                                sum[static_cast<size_t>(l)] += v;
                            }
                        }
                    for (int l = 0; l < lanes; ++l) {
                        int32_t v;
                        if (kMax) {
                            v = best[static_cast<size_t>(l)];
                        } else {  // docs/quant-spec.md 第 8.1 節：.5 遠離 0（花的週期在下面加）
                            const int32_t s = sum[static_cast<size_t>(l)];
                            v = s > 0 ? (s + count / 2) / count : (s - count / 2) / count;
                        }
                        out_.at(0, oy, ox, c0 + l) = static_cast<int8_t>(std::clamp(v, p.act_min, p.act_max));
                    }
                    if (!kMax) compute_ += kDivCycles;  // 一個週期算商的一個位元；這段時間不看下一格
                }
    }

    void compute_relu(const Tile& t) {
        for (int y = t.y0; y < t.y1; ++y)
            for (int x = 0; x < g_.w; ++x)
                for (int c0 = t.c0; c0 < t.c1; c0 += cfg_.n, ++compute_)
                    for (int c = c0; c < std::min(t.c1, c0 + cfg_.n); ++c)
                        out_.at(0, y, x, c) = static_cast<int8_t>(std::max<int32_t>(ibuf_at(t, y, x, c), L_.relu_zero_point));
    }

    const Layer& L_;
    const Tensor<int8_t>& input_;
    const NpuConfig& cfg_;
    const LayerGeometry g_;
    const TilePlan plan_;
    const MacArray array_;
    std::vector<int8_t> ibuf_;
    Tensor<int8_t> out_;
    Tensor<int32_t> acc_;
    Dma dma_;
    uint64_t compute_ = 0, macs_ = 0;
    uint64_t compute_seen_ = 0;  // 上一次搬運時的 compute_
    std::vector<BusPhase> phases_;
};

Layer make_layer(LayerType type, const Tensor<int8_t>& weights, const std::vector<int32_t>& bias, const ConvParams& p) {
    Layer L;
    L.type = type;
    L.weights = weights;
    L.bias = bias;
    L.conv = p;
    return L;
}

}  // namespace

Tensor<int8_t> run_layer_cycle(const Layer& layer, const Tensor<int8_t>& input, const NpuConfig& cfg,
                               LayerStats* stats, Tensor<int32_t>* acc) {
    const Shape& is = input.shape();
    if (is.n <= 1) return TiledLayer(layer, input, cfg).run(stats, acc);
    // 一批：NPU 一次只算 1 張，所以一張一張啟動，統計加總（每張各付一次啟動與 DMA）。
    const size_t per = static_cast<size_t>(is.h) * static_cast<size_t>(is.w) * static_cast<size_t>(is.c);
    std::vector<int8_t> out_data;
    std::vector<int32_t> acc_data;
    Shape os{};
    LayerStats sum;
    for (int b = 0; b < is.n; ++b) {
        Tensor<int8_t> one(Shape{1, is.h, is.w, is.c});
        std::copy_n(input.data().begin() + static_cast<std::ptrdiff_t>(per * static_cast<size_t>(b)), per,
                    one.data().begin());
        LayerStats st;
        Tensor<int32_t> a(Shape{1, 1, 1, 1});
        const Tensor<int8_t> o = TiledLayer(layer, one, cfg).run(&st, acc ? &a : nullptr);
        os = o.shape();
        out_data.insert(out_data.end(), o.data().begin(), o.data().end());
        if (acc) acc_data.insert(acc_data.end(), a.data().begin(), a.data().end());
        sum.compute_cycles += st.compute_cycles;
        sum.total_cycles += st.total_cycles;
        sum.useful_macs += st.useful_macs;
        sum.ext_bytes += st.ext_bytes;
        sum.transfer_cycles += st.transfer_cycles;
        sum.wait_cycles += st.wait_cycles;
        sum.tiles += st.tiles;
    }
    const Shape batch{is.n, os.h, os.w, os.c};
    Tensor<int8_t> out(batch);
    out.data() = std::move(out_data);
    if (acc) {
        *acc = Tensor<int32_t>(batch);
        acc->data() = std::move(acc_data);
    }
    if (stats) *stats = sum;
    return out;
}

Tensor<int8_t> cycle_conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter, const std::vector<int32_t>& bias,
                            const ConvParams& p, const NpuConfig& cfg, LayerStats* stats, Tensor<int32_t>* acc) {
    return run_layer_cycle(make_layer(LayerType::Conv2d, filter, bias, p), input, cfg, stats, acc);
}

Tensor<int8_t> cycle_depthwise_conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter,
                                      const std::vector<int32_t>& bias, const ConvParams& p, const NpuConfig& cfg,
                                      LayerStats* stats, Tensor<int32_t>* acc) {
    return run_layer_cycle(make_layer(LayerType::Depthwise, filter, bias, p), input, cfg, stats, acc);
}

Tensor<int8_t> cycle_fully_connected(const Tensor<int8_t>& input, const Tensor<int8_t>& weights,
                                     const std::vector<int32_t>& bias, const ConvParams& p, const NpuConfig& cfg,
                                     LayerStats* stats, Tensor<int32_t>* acc) {
    return run_layer_cycle(make_layer(LayerType::FullyConnected, weights, bias, p), input, cfg, stats, acc);
}

Tensor<int8_t> cycle_max_pool(const Tensor<int8_t>& input, const PoolParams& p, const NpuConfig& cfg,
                              LayerStats* stats) {
    Layer L;
    L.type = LayerType::MaxPool;
    L.pool = p;
    return run_layer_cycle(L, input, cfg, stats, nullptr);
}

Tensor<int8_t> cycle_avg_pool(const Tensor<int8_t>& input, const PoolParams& p, const NpuConfig& cfg,
                              LayerStats* stats) {
    Layer L;
    L.type = LayerType::AvgPool;
    L.pool = p;
    return run_layer_cycle(L, input, cfg, stats, nullptr);
}

Tensor<int8_t> cycle_relu(const Tensor<int8_t>& input, int32_t zero_point, const NpuConfig& cfg, LayerStats* stats) {
    Layer L;
    L.type = LayerType::Relu;
    L.relu_zero_point = zero_point;
    return run_layer_cycle(L, input, cfg, stats, nullptr);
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

void check_fits(const Layer& L, const Tensor<int8_t>& input, const NpuConfig& cfg) {
    plan_tiles(layer_geometry(L, input), cfg);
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
        LayerStats st;
        LayerOutput o{Tensor<int8_t>(Shape{1, 1, 1, 1}), std::nullopt};
        Tensor<int32_t> acc(Shape{1, 1, 1, 1});
        const bool mac = L.type == LayerType::Conv2d || L.type == LayerType::Depthwise ||
                         L.type == LayerType::FullyConnected;
        try {
            o.out = run_layer_cycle(L, *cur, cfg, &st, mac ? &acc : nullptr);
        } catch (const NpuError& e) {
            throw NpuError(e.code, "第 " + std::to_string(i) + " 層 " + e.what());
        }
        if (mac) o.acc = std::move(acc);
        if (stats) stats->push_back(st);
        outs.push_back(std::move(o));
        cur = &outs.back().out;
        ++i;
    }
    return outs;
}

}  // namespace bitexact::npu
