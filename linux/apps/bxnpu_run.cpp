// linux/apps/bxnpu_run.cpp — 一般的 Linux 程式，用 NPU 跑完小 CNN（Step 52）。
//
// 用法：bxnpu_run [--check] [--count N] <模型檔> <影像檔>
//   --check  每一層另外用功能模型（src/npu/，同一份 C++ 編成 riscv64）算一次，指出第一個不同的座標
// 印出的格式和韌體的 npu_demo、scripts/npu_fw_reference.py 相同，可以逐行比。
// 結束碼：0 = 跑完、1 = 出錯或 --check 不同、2 = 用法錯誤。
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "bitexact/npu/model.h"
#include "npu_session.h"

namespace npu = bitexact::npu;

namespace {

std::vector<unsigned char> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("打不開 " + path);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

uint32_t le32(const std::vector<unsigned char>& b, size_t at) {
    return b[at] | uint32_t{b[at + 1]} << 8 | uint32_t{b[at + 2]} << 16 | uint32_t{b[at + 3]} << 24;
}

uint32_t crc32(uint32_t crc, const uint8_t* p, size_t n) {  // 和 zlib 相同，可以接著算
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int k = 0; k < 8; ++k) crc = crc >> 1 ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

constexpr uint32_t align(size_t n, size_t to) { return static_cast<uint32_t>((n + to - 1) / to * to); }

// 緩衝區怎麼分：前面是全部的層紀錄（載入一次），後面兩塊輪流當輸入與輸出，層與層之間不用搬資料。
struct Plan {
    std::vector<uint32_t> record;    // 第 k 層的紀錄在哪裡
    std::vector<int32_t> in_zp;      // 第 k 層輸入的 zero point
    uint32_t area[2] = {0, 0};
};

Plan load_model(const npu::NpuSession& s, const npu::Model& model, const std::vector<unsigned char>& file) {
    Plan p;
    size_t from = 32, largest = model.input_shape().elements();  // 模型檔的標頭 32 個位元組
    uint32_t to = 0;
    int32_t zp = model.input_zero_point();
    std::vector<std::pair<size_t, size_t>> pieces;
    for (const npu::Layer& L : model.layers()) {  // Model::parse 檢查過，每一筆都在檔案裡
        const size_t size = 8 + size_t{le32(file, from + 4)};
        p.record.push_back(to);
        p.in_zp.push_back(zp);
        pieces.emplace_back(from, size);
        using T = npu::LayerType;
        if (L.type == T::Conv2d || L.type == T::Depthwise || L.type == T::FullyConnected) zp = L.conv.output_zero_point;
        largest = std::max(largest, L.output_shape.elements());
        from += size;
        to = align(to + size, 4);  // NPU 要層紀錄對齊 4 個位元組；檔案裡是一筆接著一筆，不保證對齊
    }
    p.area[0] = align(to, 64);
    p.area[1] = align(p.area[0] + largest, 64);
    if (p.area[1] + largest > s.buffer().size()) throw std::runtime_error("模型放不進 NPU 的緩衝區");
    for (size_t k = 0; k < pieces.size(); ++k)
        std::copy_n(file.data() + pieces[k].first, pieces[k].second, s.buffer().data() + p.record[k]);
    return p;
}

std::string where(int image, size_t layer, const npu::Layer& L) {
    return "第 " + std::to_string(image) + " 張、第 " + std::to_string(layer) + " 層（" + npu::layer_name(L.type) + "）";
}

// 和功能模型的輸出比；不同就說出是哪一張、哪一層、哪一個座標。
void compare(int image, size_t layer, const npu::Layer& L, const int8_t* got, const npu::Tensor<int8_t>& want) {
    const npu::Shape& shape = want.shape();
    for (int h = 0; h < shape.h; ++h)
        for (int w = 0; w < shape.w; ++w)
            for (int c = 0; c < shape.c; ++c) {
                const size_t i = want.offset(0, h, w, c);
                if (got[i] == want.data()[i]) continue;
                throw std::runtime_error("和功能模型不同：" + where(image, layer, L) + "的 [" + std::to_string(h) + ", " + std::to_string(w) + ", " +
                                         std::to_string(c) + "]：NPU 是 " + std::to_string(got[i]) + "，功能模型是 " +
                                         std::to_string(want.data()[i]));
            }
}

// 整個字都是數字、大於 0、放得進 int 才算。
bool positive(const char* text, int* value) {
    const char* end = text + std::strlen(text);
    const auto [p, ec] = std::from_chars(text, end, *value);
    return ec == std::errc() && p == end && *value > 0;
}

int run(const std::string& model_path, const std::string& image_path, int count, bool check) {
    const auto file = read_file(model_path);
    const npu::Model model = npu::Model::parse(file);
    const npu::TestImages images = npu::load_test_images(image_path);
    const int total = static_cast<int>(images.images.size());
    if (!(images.shape == model.input_shape())) throw std::runtime_error("影像的形狀和模型的輸入不同");
    if (total == 0) throw std::runtime_error("影像檔裡沒有影像");
    if (count == 0) count = total;
    if (count > total) throw std::runtime_error("影像只有 " + std::to_string(total) + " 張");
    const size_t layers = model.layers().size();
    if (model.layers().back().output_shape.elements() > 10) throw std::runtime_error("最後一層超過 10 類，預測印不下");

    npu::NpuSession session;
    const Plan plan = load_model(session, model, file);
    const auto at = [&session](uint32_t offset) { return session.buffer().data() + offset; };

    std::vector<uint32_t> crc(layers, 0);
    std::string predictions;
    int correct = 0;
    uint64_t cycles = 0;
    for (int n = 0; n < count; ++n) {
        const auto& image = images.images[static_cast<size_t>(n)];
        std::memcpy(at(plan.area[0]), image.data().data(), image.data().size());
        const std::vector<npu::LayerOutput> want = check ? model.run(image) : std::vector<npu::LayerOutput>();
        npu::Shape shape = model.input_shape();
        for (size_t k = 0; k < layers; ++k) {
            const uint32_t input = plan.area[k % 2], output = plan.area[(k + 1) % 2];
            const npu::Layer& L = model.layers()[k];
            npu::NpuResult r;
            try {
                r = session.run({plan.record[k], input, output, shape, plan.in_zp[k]});
            } catch (const std::exception& e) {
                throw std::runtime_error(where(n, k, L) + "：" + e.what());
            }
            if (!(r.out == L.output_shape)) throw std::runtime_error(where(n, k, L) + "：NPU 說的輸出形狀和模型不同");
            shape = r.out;
            cycles += r.cycles;
            crc[k] = crc32(crc[k], at(output), shape.elements());
            if (check) compare(n, k, L, reinterpret_cast<const int8_t*>(at(output)), want[k].out);
        }
        const auto* last = reinterpret_cast<const int8_t*>(at(plan.area[layers % 2]));
        const auto best = std::max_element(last, last + shape.elements()) - last;  // 同分取前面的
        predictions += static_cast<char>('0' + best);
        correct += best == images.labels[static_cast<size_t>(n)];
    }
    for (size_t k = 0; k < layers; ++k) {
        const npu::Shape& s = model.layers()[k].output_shape;
        std::printf("layer %zu %dx%dx%d crc 0x%08x\n", k, s.h, s.w, s.c, crc[k]);
    }
    std::printf("pred %s\ncorrect %d/%d\nstats npu_cycles %llu\n", predictions.c_str(), correct, count, static_cast<unsigned long long>(cycles));
    if (check) std::printf("check %zu layers same as the functional model\n", layers * static_cast<size_t>(count));
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    bool check = false;
    int count = 0;  // 0 = 全部
    std::vector<std::string> files;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--check") check = true;
        else if (a == "--count" && i + 1 < argc && positive(argv[i + 1], &count)) ++i;
        else if (!a.empty() && a[0] != '-') files.push_back(a);
        else files.clear(), i = argc;
    }
    if (files.size() != 2) {
        std::fprintf(stderr, "用法：bxnpu_run [--check] [--count N] <模型檔> <影像檔>\n");
        return 2;
    }
    try {
        return run(files[0], files[1], count, check);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "bxnpu_run：%s\n", e.what());
        return 1;
    }
}
