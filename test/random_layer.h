// 隨機產生一層 NPU 的工作（Step 29）：六種層，形狀與參數受約束。同一個種子永遠是同一層。
//
// 和第 27 章的隨機指令一樣，約束往容易出錯的地方加重：
//   - K、M、通道數有一半的機會剛好是 N 的倍數，或多 1、少 1（陣列的最後一塊不滿）
//   - zero point、權重、輸入有一部分全部取極端值；bias 偶爾大到讓累加器超出 int32
//   - 偶爾剛好填滿緩衝區；濾波器偶爾比輸入大（整圈都是 padding）
//   - 偶爾細長：一邊到 200，濾波器與 stride 也跟著大（RTL 的覆蓋率量出來的：計數器的高位元從沒動過）
//   - 啟用函數的上下限（ReLU6 那一種）也隨機（同上：act_max 的 8 個位元從沒動過）
// 放不進緩衝區的形狀重新挑（RTL 不切塊）；重挑也只看種子，所以還是可重現。
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <random>
#include <string>

#include "bitexact/npu/layer_config.h"
#include "bitexact/npu/layers.h"
#include "bitexact/npu/mac_array.h"
#include "bitexact/npu/model.h"
#include "bitexact/npu/tiling.h"

namespace bitexact::test {

// 一層的形狀。cout：conv2d、全連接的輸出通道；depthwise 的輸出通道是輸入的 mult 倍。
struct LayerPlan {
    npu::LayerType type = npu::LayerType::Relu;
    npu::Shape in{1, 1, 1, 1};
    int fh = 1, fw = 1, sh = 1, sw = 1;
    npu::Padding pad = npu::Padding::Valid;
    int cout = 1, mult = 1;
};

struct RandomLayer {
    npu::Layer layer;
    npu::Tensor<int8_t> input{npu::Shape{1, 1, 1, 1}};
    npu::LayerGeometry geometry;
    LayerPlan plan;
    npu::LayerConfig config() const { return npu::layer_config(layer, geometry); }
};

class LayerGenerator {
  public:
    explicit LayerGenerator(uint64_t seed) : rng_(seed) {}

    // 形狀也隨機。
    RandomLayer next() {
        for (;;) {
            try {
                RandomLayer r = fill(shape());
                if (!slow(r.geometry) && npu::plan_tiles(r.geometry, npu::NpuConfig{}).tiles.size() == 1) return r;
            } catch (const npu::NpuError&) {  // 連一塊都放不下
            } catch (const std::invalid_argument&) {  // valid padding 時窗口比輸入大之類的形狀
            }
        }
    }

    // 這一層大約要算幾次窗口。超過 kMaxSteps 的不產生；縮短時也用同一個上限（shrink 不能越縮越慢）。
    static constexpr int64_t kMaxSteps = 20000;
    static int64_t steps(const npu::LayerGeometry& g) {
        const int64_t c = g.type == Type::Depthwise ? int64_t{8} * g.cout : g.cin;  // depthwise 一次只做一個通道
        return int64_t{g.oh} * g.ow * g.fh * g.fw * ((c + 7) / 8);
    }

    // 形狀固定，其他（數值、zero point、上下限）隨機。
    RandomLayer fill(const LayerPlan& s) {
        RandomLayer r;
        r.plan = s;
        npu::Layer& L = r.layer;
        L.type = s.type;
        r.input = tensor(s.in, -128);
        switch (s.type) {
            case Type::MaxPool:
            case Type::AvgPool:
                L.pool.filter_h = s.fh, L.pool.filter_w = s.fw, L.pool.stride_h = s.sh, L.pool.stride_w = s.sw, L.pool.padding = s.pad;
                clamp(L.pool.act_min, L.pool.act_max);
                break;
            case Type::Relu: L.relu_zero_point = zero_point(); break;
            case Type::Conv2d: mac(L, npu::Shape{s.cout, s.fh, s.fw, s.in.c}, s); break;
            case Type::Depthwise:
                L.conv.depth_multiplier = s.mult;
                mac(L, npu::Shape{1, s.fh, s.fw, s.in.c * s.mult}, s);
                break;
            case Type::FullyConnected: mac(L, npu::Shape{s.cout, 1, 1, s.in.h * s.in.w * s.in.c}, s); break;
        }
        r.geometry = npu::layer_geometry(L, r.input);
        return r;
    }

  private:
    using Type = npu::LayerType;
    // 大窗口掃過長長的圖，一層就要幾十萬個週期，抵得過幾百層：重挑。
    static bool slow(const npu::LayerGeometry& g) { return steps(g) > kMaxSteps; }
    int in(int lo, int hi) { return lo + static_cast<int>(rng_() % static_cast<uint64_t>(hi - lo + 1)); }
    bool one_in(int n) { return in(1, n) == 1; }
    // 1 到 hi 的大小，一半卡在 N = 8 的倍數附近。
    // 兩次亂數分兩行抽：寫在同一個加法的兩邊，C++ 沒有規定先抽哪一個，換編譯器同一個種子就會變成另一層。
    int size(int hi) {
        if (!one_in(2)) return in(1, hi);
        const int blocks = in(1, std::max(1, hi / 8));
        const int off = in(-1, 1);
        return std::clamp(8 * blocks + off, 1, hi);
    }
    int zero_point() { return one_in(3) ? (one_in(2) ? -128 : 127) : in(-128, 127); }

    // 啟用函數的上下限：一半不夾（−128 到 127），一半隨便兩個數。
    void clamp(int32_t& lo, int32_t& hi) {
        if (one_in(2)) return;
        lo = in(-128, 127), hi = in(-128, 127);
        if (lo > hi) std::swap(lo, hi);
    }

    npu::Tensor<int8_t> tensor(npu::Shape s, int lo) {
        npu::Tensor<int8_t> t(s);
        const int style = in(0, 5);  // 0：全是最小；1：全是最大；2：只有兩端；其他：平均
        for (auto& v : t.data()) {
            const bool high = style == 1 || (style == 2 && one_in(2));
            v = static_cast<int8_t>(style > 2 ? in(lo, 127) : high ? 127 : lo);
        }
        return t;
    }

    LayerPlan shape() {
        const Type types[] = {Type::Conv2d, Type::Conv2d, Type::Depthwise, Type::MaxPool, Type::AvgPool, Type::Relu, Type::FullyConnected};
        LayerPlan s{.type = types[in(0, 6)], .in = {1, 1, 1, 1}};
        if (s.type == Type::FullyConnected) {
            s.in = {1, in(1, 3), in(1, 3), size(32)};
            s.cout = one_in(2) ? in(1, 40) : size(40);
            if (one_in(20)) s.in = {1, 4, 5, 409}, s.cout = 1;                 // K = 8180，上限：WBUF 剛好填滿
            else if (one_in(15)) s.in = {1, 1, 1, in(1, 4)}, s.cout = in(41, 620);  // M 很大：K 要很小，權重才放得下
            else if (one_in(2)) s.in = {1, 1, 1, in(1, 64)};                   // K 除以 8 的餘數平均
            return s;
        }
        s.in = {1, in(1, 12), in(1, 12), size(s.type == Type::Conv2d ? 24 : 32)};
        s.fh = in(1, 5), s.fw = in(1, 5), s.sh = in(1, 3), s.sw = in(1, 3);
        s.pad = one_in(3) ? npu::Padding::Valid : npu::Padding::Same;
        s.cout = size(24);
        s.mult = one_in(2) ? 1 : in(1, 9);
        if (one_in(8)) {  // 細長的圖：直的或橫的；三分之一長到規格的上限 1024
            const bool tall = one_in(2);
            const int longest = one_in(3) ? 1024 : 200, length = in(13, longest);
            s.in = {1, tall ? length : in(1, 3), tall ? in(1, 3) : length, in(1, longest > 200 ? 3 : 10)};
            (tall ? s.fh : s.fw) = in(1, one_in(2) ? longest : 40);
            (tall ? s.sh : s.sw) = in(1, one_in(2) ? longest : 20);
        } else if (one_in(16)) {  // 通道很多
            s.in = {1, 1, 1, in(33, 1024)};
            s.fh = in(1, 2), s.fw = 1;
        } else if (s.type == Type::Conv2d && one_in(10)) {  // 輸出 16 × 16：累加器的 256 列剛好用完
            s.in = {1, 16, 16, in(1, 16)}, s.sh = s.sw = 1, s.pad = npu::Padding::Same;
        } else if (s.type == Type::Relu && one_in(8)) {  // 剛好 8192：IBUF 與 OBUF 都填滿
            s.in = {1, 32, 32, 8};
        }
        if (s.type == Type::Relu) s.fh = s.fw = s.sh = s.sw = 1;
        return s;
    }

    // 有權重的三種層共用的參數。weights 的形狀照各層的約定（include/bitexact/npu/conv.h）。
    void mac(npu::Layer& L, npu::Shape weights, const LayerPlan& s) {
        const int cout = L.type == Type::Depthwise ? weights.c : weights.n;
        L.weights = tensor(weights, -127);
        npu::ConvParams& p = L.conv;
        p.stride_h = s.sh, p.stride_w = s.sw, p.padding = s.pad;
        p.input_zero_point = zero_point();
        p.output_zero_point = zero_point();
        clamp(p.act_min, p.act_max);
        const bool huge = one_in(30);  // 一加就超出 int32
        for (int c = 0; c < cout; ++c) {
            p.output_multiplier.push_back(in(1 << 30, std::numeric_limits<int32_t>::max()));
            p.output_shift.push_back(one_in(10) ? in(-31, 0) : in(-14, -4));
            L.bias.push_back(huge && one_in(2) ? (one_in(2) ? std::numeric_limits<int32_t>::max() : std::numeric_limits<int32_t>::min())
                                               : in(-30000, 30000));
        }
    }
    std::mt19937_64 rng_;
};

// 一行說完這一層：種子就能重做，這行給人看。
inline std::string describe(const RandomLayer& r) {
    const npu::LayerGeometry& g = r.geometry;
    const npu::ConvParams& p = r.layer.conv;
    const auto n = [](int v) { return std::to_string(v); };
    return std::string(npu::layer_name(g.type)) + "：輸入 " + n(g.h) + "×" + n(g.w) + "×" + n(g.cin) + "、輸出 " + n(g.oh) + "×" + n(g.ow) +
           "×" + n(g.cout) + "、窗口 " + n(g.fh) + "×" + n(g.fw) + "、stride " + n(g.stride_h) + "×" + n(g.stride_w) + "、補上 " +
           n(g.pad_top) + " 左 " + n(g.pad_left) + "、夾到 " + n(r.config().act_min) + " 到 " + n(r.config().act_max) + "、zero point 入 " + n(p.input_zero_point) + " 出 " + n(p.output_zero_point);
}

}  // namespace bitexact::test
