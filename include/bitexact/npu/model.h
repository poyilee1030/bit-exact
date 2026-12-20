// NPU 功能模型的模型檔與推論（Step 13）。格式見 docs/model-format.md。
#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/layers.h"
#include "bitexact/npu/tensor.h"

namespace bitexact::npu {

// 模型檔或測試影像檔不合格式：what() 說明哪裡不對。
class ModelError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

enum class LayerType : uint32_t { Conv2d = 1, Depthwise = 2, MaxPool = 3, AvgPool = 4, Relu = 5, FullyConnected = 6 };

const char* layer_name(LayerType t);

struct Layer {
    LayerType type = LayerType::Relu;
    ConvParams conv;           // conv2d、depthwise、fully_connected（含輸入與輸出的 zero point）
    PoolParams pool;           // max_pool、avg_pool
    int32_t relu_zero_point = 0;
    Tensor<int8_t> weights{Shape{1, 1, 1, 1}};
    std::vector<int32_t> bias;
    float output_scale = 0.0f;
    Shape output_shape;
};

// 一層的輸出；acc 只有 conv2d、depthwise、fully_connected 有。
struct LayerOutput {
    Tensor<int8_t> out;
    std::optional<Tensor<int32_t>> acc;
};

class Model {
  public:
    // 從檔案內容解析並檢查（形狀一層一層接得上、參數在規格的範圍內）；不合丟 ModelError。
    static Model parse(const std::vector<unsigned char>& bytes);
    static Model load(const std::string& path);

    const Shape& input_shape() const { return input_shape_; }
    float input_scale() const { return input_scale_; }
    int32_t input_zero_point() const { return input_zero_point_; }
    const std::vector<Layer>& layers() const { return layers_; }

    // 跑一張（或一批）輸入，回傳每一層的輸出。
    std::vector<LayerOutput> run(const Tensor<int8_t>& input) const;

  private:
    Shape input_shape_;
    float input_scale_ = 0.0f;
    int32_t input_zero_point_ = 0;
    std::vector<Layer> layers_;
};

struct TestImages {
    Shape shape;  // 一張的形狀（N = 1）
    std::vector<uint8_t> labels;
    std::vector<Tensor<int8_t>> images;
};
TestImages load_test_images(const std::string& path);
TestImages parse_test_images(const std::vector<unsigned char>& bytes);

}  // namespace bitexact::npu
