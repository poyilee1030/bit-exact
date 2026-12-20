#include "bitexact/npu/model.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>

namespace bitexact::npu {

const char* layer_name(LayerType t) {
    switch (t) {
        case LayerType::Conv2d: return "conv2d";
        case LayerType::Depthwise: return "depthwise_conv2d";
        case LayerType::MaxPool: return "max_pool";
        case LayerType::AvgPool: return "avg_pool";
        case LayerType::Relu: return "relu";
        case LayerType::FullyConnected: return "fully_connected";
    }
    return "?";
}

namespace {

// 小端序的讀取器：每次讀之前檢查長度，不夠就丟 ModelError（檔案被截斷）。
class Reader {
  public:
    Reader(const std::vector<unsigned char>& d, size_t begin, size_t end) : d_(&d), pos_(begin), end_(end) {}
    template <typename T>
    T get(const char* what) {
        if (end_ - pos_ < sizeof(T)) throw ModelError(std::string("檔案被截斷：讀不到") + what);
        T v;
        std::memcpy(&v, d_->data() + pos_, sizeof v);  // 檔案和 x86、RISC-V 一樣是小端序
        pos_ += sizeof v;
        return v;
    }
    void bytes(std::vector<int8_t>& out, size_t n, const char* what) {
        if (end_ - pos_ < n) throw ModelError(std::string("檔案被截斷：讀不到") + what);
        out.resize(n);
        std::memcpy(out.data(), d_->data() + pos_, n);
        pos_ += n;
    }
    size_t pos() const { return pos_; }
    size_t left() const { return end_ - pos_; }

  private:
    const std::vector<unsigned char>* d_;
    size_t pos_;
    size_t end_;
};

[[noreturn]] void bad(size_t layer, LayerType t, const std::string& why) {
    std::ostringstream o;
    o << "第 " << layer << " 層（" << layer_name(t) << "）：" << why;
    throw ModelError(o.str());
}

void read_per_channel(Reader& r, Layer& L, int cout) {
    for (int c = 0; c < cout; ++c) {
        L.conv.output_multiplier.push_back(r.get<int32_t>("乘數"));
        L.conv.output_shift.push_back(r.get<int32_t>("位移"));
        L.bias.push_back(r.get<int32_t>("bias"));
    }
}

// 1–1024 的維度；先檢查再相乘，避免奇怪的檔案讓大小算出來溢位。
bool sane_dim(int32_t v) { return v >= 1 && v <= 1024; }

// 依內容算大小時用（NPU 的檢查順序：位元組數在維度之前）：負的維度算不出大小，乘積溢位時夾在最大值。
// 兩種情況都不可能等於實際的 B，所以會報「位元組數不對」。
uint64_t sat_mul(uint64_t a, uint64_t b) {
    if (a != 0 && b > UINT64_MAX / a) return UINT64_MAX;
    return a * b;
}
uint64_t raw_size(std::initializer_list<int64_t> terms_base, std::initializer_list<std::initializer_list<int64_t>> products) {
    uint64_t total = 0;
    for (int64_t t : terms_base) {
        if (t < 0) return UINT64_MAX;
        total += static_cast<uint64_t>(t);
    }
    for (const auto& prod : products) {
        uint64_t v = 1;
        for (int64_t f : prod) {
            if (f < 0) return UINT64_MAX;
            v = sat_mul(v, static_cast<uint64_t>(f));
        }
        if (v > UINT64_MAX - total) return UINT64_MAX;
        total += v;
    }
    return total;
}

// 讀檔時每一層都用全 0 的輸入真的跑一次（D31），所以先擋掉跑起來太花時間或記憶體的檔案：
// 一個 40 位元組的檔案就能宣告 1 GiB 的輸入。上限遠大於這個專案會用到的模型。
constexpr uint64_t kMaxElements = uint64_t{1} << 22;  // 每個張量最多約 400 萬個值
constexpr uint64_t kMaxWork = uint64_t{1} << 28;      // 每一層最多約 2.7 億次乘加（或比較）


}  // namespace

RecordCheck parse_layer_record(uint32_t type, const std::vector<unsigned char>& bytes, size_t begin, size_t size,
                               const Shape& cur, int32_t cur_zp, Layer* out, bool shape_first) {
    if (type < 1 || type > 6) throw std::invalid_argument("parse_layer_record：種類要在 1–6");
    if (begin > bytes.size() || size > bytes.size() - begin) throw std::invalid_argument("parse_layer_record：範圍超出");
    Layer L;
    L.type = static_cast<LayerType>(type);
    Reader b(bytes, begin, begin + size);
    auto shape = [](const std::string& why) { return RecordCheck{RecordError::Shape, why}; };
    auto wrong_size = [&](size_t want) {
        return RecordCheck{RecordError::Size, "位元組數是 " + std::to_string(size) + "，依內容應該是 " + std::to_string(want)};
    };
    // 標頭讀不完整：內容本身就說不出大小，算成位元組數不對（規格 7.2 第 3 步）。
    auto header = [&](size_t n) { return size >= n; };
    switch (L.type) {
        case LayerType::Conv2d:
        case LayerType::Depthwise: {
            const bool dw = L.type == LayerType::Depthwise;
            if (!header(44)) return RecordCheck{RecordError::Size, "位元組數是 " + std::to_string(size) + "，讀不完卷積的參數"};
            int32_t v[10];
            for (auto& x : v) x = b.get<int32_t>("卷積的參數");
            const int32_t fh = v[0], fw = v[1], cin = v[2], k = v[3];  // k：conv2d 是 C_out，depthwise 是 M
            if (!shape_first) {  // NPU：先比位元組數（規格 7.2 第 3 步），維度不合是第 4 步
                const int64_t cout_raw = dw ? int64_t{cin} * k : int64_t{k};
                const uint64_t want_raw =
                    cin < 0 ? UINT64_MAX
                            : raw_size({44}, {{12, cout_raw}, {fh, fw, cout_raw, dw ? 1 : int64_t{cin}}});
                if (want_raw != size) return RecordCheck{RecordError::Size, "位元組數是 " + std::to_string(size) + "，和內容不符"};
            }
            if (!sane_dim(fh) || !sane_dim(fw) || !sane_dim(cin) || !sane_dim(k)) return shape("維度要在 1–1024");
            const int32_t cout = dw ? cin * k : k;
            const size_t want = 44 + static_cast<size_t>(cout) * 12 +
                                static_cast<size_t>(fh) * static_cast<size_t>(fw) * static_cast<size_t>(dw ? cout : cout * cin);
            const bool cin_ok = cin == cur.c;
            if (shape_first && !cin_ok) return shape("C_in 和輸入的通道數不同");
            if (want != size) return wrong_size(want);
            if (!cin_ok) return shape("C_in 和輸入的通道數不同");
            L.conv.stride_h = v[4];
            L.conv.stride_w = v[5];
            if (v[6] != 0 && v[6] != 1) return shape("padding 要是 0（VALID）或 1（SAME）");
            L.conv.padding = v[6] ? Padding::Same : Padding::Valid;
            L.conv.act_min = v[7];
            L.conv.act_max = v[8];
            L.conv.output_zero_point = v[9];
            L.conv.input_zero_point = cur_zp;
            L.conv.depth_multiplier = dw ? k : 1;
            L.output_scale = b.get<float>("輸出 scale");
            read_per_channel(b, L, cout);
            L.weights = Tensor<int8_t>(dw ? Shape{1, fh, fw, cout} : Shape{cout, fh, fw, cin});
            b.bytes(L.weights.data(), L.weights.shape().elements(), "權重");
            break;
        }
        case LayerType::MaxPool:
        case LayerType::AvgPool: {
            if (size != 28) return wrong_size(28);
            int32_t v[7];
            for (auto& x : v) x = b.get<int32_t>("池化的參數");
            if (!sane_dim(v[0]) || !sane_dim(v[1]) || !sane_dim(v[2]) || !sane_dim(v[3]))
                return shape("濾波器與 stride 要在 1–1024");
            if (v[4] != 0 && v[4] != 1) return shape("padding 要是 0（VALID）或 1（SAME）");
            L.pool = PoolParams{v[0], v[1], v[2], v[3], v[4] ? Padding::Same : Padding::Valid, v[5], v[6]};
            break;
        }
        case LayerType::Relu:
            if (size != 0) return wrong_size(0);
            L.relu_zero_point = cur_zp;
            break;
        case LayerType::FullyConnected: {
            if (!header(24)) return RecordCheck{RecordError::Size, "位元組數是 " + std::to_string(size) + "，讀不完全連接的參數"};
            int32_t v[5];
            for (auto& x : v) x = b.get<int32_t>("全連接的參數");
            const int32_t k = v[0], cout = v[1];
            if (!shape_first && raw_size({24}, {{12, cout}, {cout, k}}) != size)  // NPU：位元組數在範圍之前
                return RecordCheck{RecordError::Size, "位元組數是 " + std::to_string(size) + "，和內容不符"};
            if (k < 1 || k > (1 << 20) || !sane_dim(cout)) return shape("K、C_out 超出範圍");
            const size_t want = 24 + static_cast<size_t>(cout) * 12 + static_cast<size_t>(cout) * static_cast<size_t>(k);
            const bool k_ok =
                static_cast<size_t>(k) == static_cast<size_t>(cur.h) * static_cast<size_t>(cur.w) * static_cast<size_t>(cur.c);
            const std::string k_why = "K = " + std::to_string(k) + "，但輸入是 " + std::to_string(cur.h) + "×" +
                                      std::to_string(cur.w) + "×" + std::to_string(cur.c);
            // 檔案的讀取器先比形狀再比大小：K 寫錯時大小也會跟著錯，但「K 對不上」比「位元組數不對」好懂。
            if (shape_first && !k_ok) return shape(k_why);
            if (want != size) return wrong_size(want);
            if (!k_ok) return shape(k_why);
            L.conv.act_min = v[2];
            L.conv.act_max = v[3];
            L.conv.output_zero_point = v[4];
            L.conv.input_zero_point = cur_zp;
            L.output_scale = b.get<float>("輸出 scale");
            read_per_channel(b, L, cout);
            L.weights = Tensor<int8_t>(Shape{cout, 1, 1, k});
            b.bytes(L.weights.data(), L.weights.shape().elements(), "權重");
            break;
        }
    }
    // 形狀與參數（規格 7.2 第 4 步）：和功能模型同一組檢查（Step 15），順便拿到輸出形狀。
    // 只看形狀、不跑資料，所以很大的層也不會在這裡花時間，也不會因為資料溢位。
    try {
        switch (L.type) {
            case LayerType::Conv2d:
            case LayerType::Depthwise: {
                const ConvGeometry g = check_conv_args(cur, L.weights, L.bias, L.conv, L.type == LayerType::Depthwise);
                L.output_shape = Shape{cur.n, g.oh, g.ow, g.cout};
                break;
            }
            case LayerType::MaxPool:
            case LayerType::AvgPool: {
                const PoolGeometry g = check_pool_args(layer_name(L.type), cur, L.pool);
                L.output_shape = Shape{cur.n, g.oh, g.ow, cur.c};
                break;
            }
            case LayerType::Relu:
                check_relu_args(L.relu_zero_point);
                L.output_shape = cur;
                break;
            case LayerType::FullyConnected:
                check_fully_connected_args(cur, L.weights, L.bias, L.conv);
                L.output_shape = Shape{cur.n, 1, 1, L.weights.shape().n};
                break;
        }
    } catch (const std::invalid_argument& e) {
        return shape(e.what());
    }
    if ((L.type == LayerType::Conv2d || L.type == LayerType::Depthwise || L.type == LayerType::FullyConnected) &&
        !(std::isfinite(L.output_scale) && L.output_scale > 0.0f))
        return shape("輸出 scale 要是正數");
    // 上限（規格 7.2 第 5 步、第 8 節）：每個張量最多 2^22 個值、每一層最多 2^28 次乘加（或比較）。
    {
        const Shape& os = L.output_shape;
        const Shape& ws = L.weights.shape();
        uint64_t work = os.elements();
        switch (L.type) {
            case LayerType::Conv2d:
                work = sat_mul(os.elements(), static_cast<uint64_t>(ws.h) * static_cast<uint64_t>(ws.w) *
                                                  static_cast<uint64_t>(ws.c));
                break;
            case LayerType::Depthwise:
                work = sat_mul(os.elements(), static_cast<uint64_t>(ws.h) * static_cast<uint64_t>(ws.w));
                break;
            case LayerType::MaxPool:
            case LayerType::AvgPool:
                work = sat_mul(os.elements(),
                               static_cast<uint64_t>(L.pool.filter_h) * static_cast<uint64_t>(L.pool.filter_w));
                break;
            case LayerType::Relu: break;
            case LayerType::FullyConnected: work = sat_mul(os.elements(), static_cast<uint64_t>(ws.c)); break;
        }
        if (cur.elements() > kMaxElements || os.elements() > kMaxElements || work > kMaxWork)
            return RecordCheck{RecordError::TooLarge, "太大：輸出或運算量超過功能模型的上限"};
    }
    if (out) *out = std::move(L);
    return {};
}

Model Model::parse(const std::vector<unsigned char>& bytes) {
    Reader r(bytes, 0, bytes.size());
    if (bytes.size() < 4 || std::memcmp(bytes.data(), "BXNN", 4) != 0)
        throw ModelError(bytes.size() < 4 ? "檔案被截斷：讀不到魔術字" : "魔術字不是 BXNN：不是模型檔");
    r.get<uint32_t>("魔術字");
    if (r.get<uint32_t>("版本") != 1) throw ModelError("版本不是 1");
    const uint32_t count = r.get<uint32_t>("層數");
    if (count < 1 || count > 64) throw ModelError("層數要在 1–64");
    Model m;
    const int32_t h = r.get<int32_t>("輸入形狀"), w = r.get<int32_t>("輸入形狀"), c = r.get<int32_t>("輸入形狀");
    if (!sane_dim(h) || !sane_dim(w) || !sane_dim(c)) throw ModelError("輸入形狀的每一維要在 1–1024");
    m.input_shape_ = Shape{1, h, w, c};
    if (m.input_shape_.elements() > kMaxElements) throw ModelError("輸入太大：超過功能模型的上限");
    m.input_scale_ = r.get<float>("輸入 scale");
    m.input_zero_point_ = r.get<int32_t>("輸入 zero point");
    if (!(std::isfinite(m.input_scale_) && m.input_scale_ > 0.0f)) throw ModelError("輸入 scale 要是正數");
    if (m.input_zero_point_ < -128 || m.input_zero_point_ > 127) throw ModelError("輸入 zero point 要在 int8 的範圍");

    Shape cur = m.input_shape_;
    int32_t cur_zp = m.input_zero_point_;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t type = r.get<uint32_t>("層的種類");
        const uint32_t size = r.get<uint32_t>("層的位元組數");
        if (type < 1 || type > 6) {
            std::ostringstream o;
            o << "第 " << i << " 層：不認得的層（種類 " << type << "）";
            throw ModelError(o.str());
        }
        if (size > r.left()) throw ModelError("檔案被截斷：第 " + std::to_string(i) + " 層的內容不完整");
        Layer L;
        const RecordCheck rc = parse_layer_record(type, bytes, r.pos(), size, cur, cur_zp, &L, true);
        if (rc.error != RecordError::None) bad(i, static_cast<LayerType>(type), rc.why);
        if (L.type == LayerType::Conv2d || L.type == LayerType::Depthwise || L.type == LayerType::FullyConnected)
            cur_zp = L.conv.output_zero_point;
        cur = L.output_shape;
        r = Reader(bytes, r.pos() + size, bytes.size());
        m.layers_.push_back(std::move(L));
    }
    if (r.left() != 0) throw ModelError("檔案最後有 " + std::to_string(r.left()) + " 個多餘的位元組");
    return m;
}

namespace {
std::vector<unsigned char> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw ModelError("無法開啟 " + path);
    return std::vector<unsigned char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
}  // namespace

Model Model::load(const std::string& path) { return parse(read_file(path)); }

std::vector<LayerOutput> Model::run(const Tensor<int8_t>& input) const {
    if (!(Shape{input.shape().n, input_shape_.h, input_shape_.w, input_shape_.c} == input.shape()))
        throw std::invalid_argument("Model::run：輸入的形狀和模型不同");
    std::vector<LayerOutput> outs;
    const Tensor<int8_t>* cur = &input;
    for (const Layer& L : layers_) {
        LayerOutput o{Tensor<int8_t>(Shape{1, 1, 1, 1}), std::nullopt};
        Tensor<int32_t> acc(Shape{1, 1, 1, 1});
        switch (L.type) {
            case LayerType::Conv2d: o.out = conv2d(*cur, L.weights, L.bias, L.conv, &acc); o.acc = acc; break;
            case LayerType::Depthwise:
                o.out = depthwise_conv2d(*cur, L.weights, L.bias, L.conv, &acc);
                o.acc = acc;
                break;
            case LayerType::MaxPool: o.out = max_pool(*cur, L.pool); break;
            case LayerType::AvgPool: o.out = avg_pool(*cur, L.pool); break;
            case LayerType::Relu: o.out = relu(*cur, L.relu_zero_point); break;
            case LayerType::FullyConnected:
                o.out = fully_connected(*cur, L.weights, L.bias, L.conv, &acc);
                o.acc = acc;
                break;
        }
        outs.push_back(std::move(o));
        cur = &outs.back().out;
    }
    return outs;
}

TestImages parse_test_images(const std::vector<unsigned char>& bytes) {
    if (bytes.size() < 4 || std::memcmp(bytes.data(), "BXIN", 4) != 0) throw ModelError("魔術字不是 BXIN：不是測試影像檔");
    Reader r(bytes, 4, bytes.size());
    if (r.get<uint32_t>("版本") != 1) throw ModelError("版本不是 1");
    const uint32_t n = r.get<uint32_t>("張數");
    const int32_t h = r.get<int32_t>("形狀"), w = r.get<int32_t>("形狀"), c = r.get<int32_t>("形狀");
    if (!sane_dim(h) || !sane_dim(w) || !sane_dim(c)) throw ModelError("形狀的每一維要在 1–1024");
    TestImages t;
    t.shape = Shape{1, h, w, c};
    const size_t per = 1 + t.shape.elements();
    if (r.left() != per * n) throw ModelError("檔案大小和張數對不上（截斷或有多餘的位元組）");
    for (uint32_t i = 0; i < n; ++i) {
        t.labels.push_back(r.get<uint8_t>("答案"));
        Tensor<int8_t> img(t.shape);
        r.bytes(img.data(), t.shape.elements(), "影像");
        t.images.push_back(std::move(img));
    }
    return t;
}

TestImages load_test_images(const std::string& path) { return parse_test_images(read_file(path)); }

}  // namespace bitexact::npu
