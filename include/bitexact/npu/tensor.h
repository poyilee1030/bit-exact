// NPU 功能模型的張量（Step 11）：形狀 [N, H, W, C]、記憶體排列、資料。
//
// 只存資料與它的排列，不管數值的意思（量化參數在 quant.h）。docs/quant-spec.md 第 5 節。
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace bitexact::npu {

enum class Layout { NHWC, NCHW };

struct Shape {
    int n = 1, h = 1, w = 1, c = 1;
    std::size_t elements() const {
        return static_cast<std::size_t>(n) * static_cast<std::size_t>(h) * static_cast<std::size_t>(w) *
               static_cast<std::size_t>(c);
    }
    bool operator==(const Shape&) const = default;
};

template <typename T>
class Tensor {
  public:
    // 每一維都要 ≥ 1；資料全部是 0。
    Tensor(Shape shape, Layout layout = Layout::NHWC) : shape_(shape), layout_(layout) {
        if (shape.n < 1 || shape.h < 1 || shape.w < 1 || shape.c < 1)
            throw std::invalid_argument("Tensor：每一維都要 ≥ 1");
        data_.assign(shape.elements(), T{});
    }

    const Shape& shape() const { return shape_; }
    Layout layout() const { return layout_; }
    std::vector<T>& data() { return data_; }
    const std::vector<T>& data() const { return data_; }

    // (n, h, w, c) 在 data() 裡的位置；座標超出範圍丟 std::out_of_range。
    std::size_t offset(int n, int h, int w, int c) const;
    T& at(int n, int h, int w, int c) { return data_[offset(n, h, w, c)]; }
    const T& at(int n, int h, int w, int c) const { return data_[offset(n, h, w, c)]; }

  private:
    Shape shape_;
    Layout layout_;
    std::vector<T> data_;
};

template <typename T>
std::size_t Tensor<T>::offset(int n, int h, int w, int c) const {
    if (n < 0 || n >= shape_.n || h < 0 || h >= shape_.h || w < 0 || w >= shape_.w || c < 0 || c >= shape_.c)
        throw std::out_of_range("Tensor：座標超出範圍");
    const auto N = static_cast<std::size_t>(n), Hi = static_cast<std::size_t>(h);
    const auto Wi = static_cast<std::size_t>(w), Ci = static_cast<std::size_t>(c);
    const auto H = static_cast<std::size_t>(shape_.h), W = static_cast<std::size_t>(shape_.w);
    const auto C = static_cast<std::size_t>(shape_.c);
    if (layout_ == Layout::NHWC) return ((N * H + Hi) * W + Wi) * C + Ci;  // C 相鄰
    return ((N * C + Ci) * H + Hi) * W + Wi;                              // NCHW：W 相鄰
}

}  // namespace bitexact::npu
