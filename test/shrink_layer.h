// 把比出不同的隨機層縮成最小的形狀（Step 30），和一層一行的文字格式（test/vectors/shrunk_layers.txt）。
#pragma once

#include <array>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>

#include "random_layer.h"

namespace bitexact::test {

// 「種類 高 寬 通道 窗口高 窗口寬 stride高 stride寬 same|valid 輸出通道 倍數 數值的種子」
struct ShrunkLayer {
    LayerPlan plan;
    uint64_t values = 1;  // LayerGenerator(values).fill(plan)
};

inline std::array<int LayerPlan::*, 6> plan_fields() {
    return {&LayerPlan::fh, &LayerPlan::fw, &LayerPlan::sh, &LayerPlan::sw, &LayerPlan::cout, &LayerPlan::mult};
}

inline std::string to_text(const ShrunkLayer& s) {
    std::ostringstream o;
    const LayerPlan& p = s.plan;
    o << npu::layer_name(p.type) << ' ' << p.in.h << ' ' << p.in.w << ' ' << p.in.c << ' ' << p.fh << ' ' << p.fw << ' ' << p.sh << ' ' << p.sw << ' '
      << (p.pad == npu::Padding::Same ? "same" : "valid") << ' ' << p.cout << ' ' << p.mult << ' ' << s.values;
    return o.str();
}

inline ShrunkLayer parse_layer(const std::string& line) {
    std::istringstream in(line);
    std::string type, pad, extra;
    ShrunkLayer s{LayerPlan{.type = npu::LayerType::Relu, .in = {1, 1, 1, 1}}, 1};
    LayerPlan& p = s.plan;
    in >> type >> p.in.h >> p.in.w >> p.in.c >> p.fh >> p.fw >> p.sh >> p.sw >> pad >> p.cout >> p.mult >> s.values;
    const bool complete = !in.fail() && !(in >> extra) && (pad == "same" || pad == "valid");
    bool known = false;
    for (const auto t : {npu::LayerType::Conv2d, npu::LayerType::Depthwise, npu::LayerType::MaxPool, npu::LayerType::AvgPool, npu::LayerType::Relu,
                         npu::LayerType::FullyConnected})
        if (type == npu::layer_name(t)) p.type = t, known = true;
    if (!complete || !known) throw std::invalid_argument("看不懂這一層：" + line);
    p.pad = pad == "same" ? npu::Padding::Same : npu::Padding::Valid;
    return s;
}

// 每個大小輪流試 1、一半、少 1，還會錯就留下；全部都不能再小為止。fails(plan) 已知成立。
inline LayerPlan shrink_plan(LayerPlan p, const std::function<bool(const LayerPlan&)>& fails) {
    const auto size_at = [](LayerPlan& q, size_t i) -> int& {
        if (i < 3) return i == 0 ? q.in.h : i == 1 ? q.in.w : q.in.c;
        return q.*plan_fields()[i - 3];
    };
    const auto one_step = [&](size_t i) {  // 第 i 個大小變小一次；不能再小回傳 false
        const int now = size_at(p, i);
        for (const int v : {1, now / 2, now - 1}) {
            if (v < 1 || v >= now) continue;
            LayerPlan q = p;
            size_at(q, i) = v;
            if (fails(q)) {
                p = q;
                return true;
            }
        }
        return false;
    };
    for (bool any = true; any;) {
        any = false;
        for (size_t i = 0; i < 9; ++i) {
            while (one_step(i)) any = true;
        }
        if (p.pad == npu::Padding::Same) {
            LayerPlan q = p;
            q.pad = npu::Padding::Valid;
            if (fails(q)) p = q, any = true;
        }
    }
    return p;
}

}  // namespace bitexact::test
