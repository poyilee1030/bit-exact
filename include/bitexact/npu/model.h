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

// 一筆層紀錄（docs/model-format.md 的一層）檢查出的問題，照 NPU 規格 7.2 的錯誤碼分類。
enum class RecordError : uint8_t { None, Size, Shape, TooLarge };
struct RecordCheck {
    RecordError error = RecordError::None;
    std::string why;  // 給人看的原因（沒有錯時是空的）
};

// 解析並檢查一筆層紀錄：種類 type（1–6，呼叫者先檢查）、bytes[begin, begin + size) 是內容（B 位元組），
// 配上這一層輸入的形狀與 zero point。合格時寫進 *out（含輸出形狀）。
// 模型檔的讀取器（Model::parse）與 NPU 裝置（Step 17）共用這一份，兩邊拒收同樣的東西。
// shape_first：模型檔先報「C_in、K 接不上」（比「位元組數不對」好懂，Step 13）；NPU 照規格 7.2 先報位元組數。
RecordCheck parse_layer_record(uint32_t type, const std::vector<unsigned char>& bytes, size_t begin, size_t size,
                               const Shape& input, int32_t input_zero_point, Layer* out, bool shape_first);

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
