// NPU 裝置（Step 17）：暫存器照 docs/npu-spec.md 第 6 節的表、協定照第 7 節、時間照第 10 節。
// 每一條規格一個測試；經暫存器啟動的層，結果要和功能模型相同、CYCLES 要和架構模型相同。
//
// 同一個檔案編兩次（Step 26）：預設裡面是架構模型；test/rtl/ 定義 BITEXACT_TEST_RTL_DEVICE，裡面換成 RTL。
// 規格一樣，測試就一樣；唯一不同的地方（DMA 的時刻、不切塊）在兩邊各有自己的測試。
#include "bitexact/npu/device.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "bitexact/bus.h"
#include "bitexact/npu/conv.h"
#include "bitexact/npu/layers.h"
#include "bitexact/npu/model.h"
#include "bitexact/npu/regs.h"
#ifdef BITEXACT_TEST_RTL_DEVICE
#include "bitexact/npu/rtl_engine.h"
#endif
#include "bitexact/ram.h"

namespace npu = bitexact::npu;
using bitexact::MemResult;
using npu::NpuDevice;
using npu::Shape;
using npu::Tensor;

namespace {

#ifdef BITEXACT_TEST_RTL_DEVICE
constexpr NpuDevice::Mode kMode = NpuDevice::Mode::Rtl;
std::unique_ptr<npu::LayerEngine> make_engine() { return std::make_unique<npu::RtlEngine>(); }
#else
constexpr NpuDevice::Mode kMode = NpuDevice::Mode::Cycle;
std::unique_ptr<npu::LayerEngine> make_engine() { return nullptr; }
#endif

constexpr uint32_t kRamBase = 0x80000000u;
constexpr uint32_t kRamSize = 64u * 1024u;
constexpr uint32_t kRec = kRamBase + 0x100;   // 層紀錄
constexpr uint32_t kIn = kRamBase + 0x4000;   // 輸入
constexpr uint32_t kOut = kRamBase + 0x8000;  // 輸出

struct Reg {
    const char* name;
    uint32_t offset, reset, rw, w1c, w1p;
};
#define BX_REG_ROW(name, off, reset, rw, w1c, w1p) Reg{#name, off, reset, rw, w1c, w1p},
const std::vector<Reg> kRegs = {NPU_REGISTER_LIST(BX_REG_ROW)};
#undef BX_REG_ROW

// 入庫的模型檔拆成一筆一筆的層紀錄（u32 種類、u32 B、B 位元組；docs/model-format.md）。
std::vector<std::vector<uint8_t>> records(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::vector<std::vector<uint8_t>> out;
    uint32_t count = 0;
    std::memcpy(&count, b.data() + 8, 4);
    size_t pos = 32;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t size = 0;
        std::memcpy(&size, b.data() + pos + 4, 4);
        out.emplace_back(b.begin() + static_cast<std::ptrdiff_t>(pos), b.begin() + static_cast<std::ptrdiff_t>(pos + 8 + size));
        pos += 8 + size;
    }
    return out;
}

// 自己組一筆 conv2d 的層紀錄（docs/model-format.md）。b_extra：故意讓 B 和內容差幾個位元組。
std::vector<uint8_t> conv_record(int fh, int fw, int cin, int cout, int stride, int b_extra = 0) {
    std::vector<uint8_t> body;
    auto i32 = [&](int32_t v) {
        for (int i = 0; i < 4; ++i) body.push_back(static_cast<uint8_t>(static_cast<uint32_t>(v) >> (8 * i)));
    };
    for (int32_t v : {fh, fw, cin, cout, stride, stride, 0, -128, 127, 0}) i32(v);
    float scale = 1.0f;
    int32_t sbits = 0;
    std::memcpy(&sbits, &scale, 4);
    i32(sbits);
    for (int c = 0; c < cout; ++c) {
        i32(1 << 30);
        i32(-1);
        i32(0);
    }
    const long n = static_cast<long>(fh > 0 ? fh : 0) * (fw > 0 ? fw : 0) * cin * cout;
    for (long k = 0; k < n; ++k) body.push_back(1);
    std::vector<uint8_t> rec;
    auto u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) rec.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    u32(1);
    u32(static_cast<uint32_t>(static_cast<int>(body.size()) + b_extra));
    rec.insert(rec.end(), body.begin(), body.end());
    for (int k = 0; k < b_extra; ++k) rec.push_back(0);
    return rec;
}

struct Fixture {
    explicit Fixture(const npu::NpuConfig& cfg = {}, NpuDevice::Mode mode = kMode)
        : ram(kRamSize), engine(make_engine()), dev(bus, kRamBase, kRamSize, cfg, mode, engine.get()) {
        bus.map(kRamBase, ram);
    }
    uint32_t rd(uint32_t off) {
        uint32_t v = 0xDEADBEEF;
        EXPECT_EQ(dev.read(off, 4, v), MemResult::Ok) << std::hex << off;
        return v;
    }
    void wr(uint32_t off, uint32_t v) { EXPECT_EQ(dev.write(off, 4, v), MemResult::Ok) << std::hex << off; }
    void put(uint32_t addr, const std::vector<uint8_t>& bytes) {
        for (size_t i = 0; i < bytes.size(); ++i)
            ASSERT_EQ(bus.write(addr + static_cast<uint32_t>(i), 1, bytes[i]), MemResult::Ok);
    }
    void put(uint32_t addr, const std::vector<int8_t>& v) {
        std::vector<uint8_t> b(v.size());
        std::memcpy(b.data(), v.data(), v.size());
        put(addr, b);
    }
    std::vector<int8_t> get(uint32_t addr, size_t n) {
        std::vector<int8_t> out(n);
        for (size_t i = 0; i < n; ++i) {
            uint32_t v = 0;
            EXPECT_EQ(bus.read(addr + static_cast<uint32_t>(i), 1, v), MemResult::Ok);
            out[i] = static_cast<int8_t>(static_cast<uint8_t>(v));
        }
        return out;
    }
    // 設定一層：紀錄在 kRec、輸入在 kIn、輸出在 kOut。
    void setup(const std::vector<uint8_t>& rec, const Shape& in, int zp, uint32_t rec_addr = kRec) {
        put(rec_addr, rec);
        wr(NPU_LAYER_ADDR_OFFSET, rec_addr);
        wr(NPU_IN_ADDR_OFFSET, kIn);
        wr(NPU_OUT_ADDR_OFFSET, kOut);
        wr(NPU_IN_H_OFFSET, static_cast<uint32_t>(in.h));
        wr(NPU_IN_W_OFFSET, static_cast<uint32_t>(in.w));
        wr(NPU_IN_C_OFFSET, static_cast<uint32_t>(in.c));
        wr(NPU_IN_ZP_OFFSET, static_cast<uint32_t>(zp) & 0xFFu);
    }
    void start() { wr(NPU_CTRL_OFFSET, NPU_CTRL_START_MASK); }
    void ticks(uint64_t n) {
        for (uint64_t i = 0; i < n; ++i) dev.tick();
    }
    uint32_t status() { return rd(NPU_STATUS_OFFSET); }

    bitexact::Ram ram;
    bitexact::SystemBus bus;
    std::unique_ptr<npu::LayerEngine> engine;
    NpuDevice dev;
};

const std::string kModel = std::string(BITEXACT_MODEL_DIR) + "/tiny_cnn.bin";

npu::TestImages images() { return npu::load_test_images(std::string(BITEXACT_MODEL_DIR) + "/test_inputs.bin"); }

// ---------- 暫存器（規格第 6 節） ----------

TEST(NpuDevice, ResetValuesMatchTheTable) {
    Fixture f;
    for (const Reg& r : kRegs) EXPECT_EQ(f.rd(r.offset), r.reset) << r.name;
}

TEST(NpuDevice, EachBitBehavesAsItsAccessType) {
    Fixture f;
    for (const Reg& r : kRegs) {
        if (r.offset == NPU_CTRL_OFFSET) continue;  // 寫全 1 會觸發 SOFT_RESET，另外測
        f.wr(r.offset, 0xFFFFFFFFu);
        // rw 寫什麼讀回什麼；ro 與保留位元不變；w1c 寫 1 清除；w1p 讀回 0。
        const uint32_t want = (r.reset & ~r.rw & ~r.w1c & ~r.w1p) | r.rw;
        EXPECT_EQ(f.rd(r.offset), want) << r.name;
        f.wr(r.offset, 0);
        EXPECT_EQ(f.rd(r.offset), r.reset & ~r.rw & ~r.w1c & ~r.w1p) << r.name << "：寫 0";
    }
    // CTRL：IRQ_EN 是 rw，START 與 SOFT_RESET 讀回 0。
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_IRQ_EN_MASK);
    EXPECT_EQ(f.rd(NPU_CTRL_OFFSET), NPU_CTRL_IRQ_EN_MASK);
    EXPECT_EQ(f.status() & NPU_STATUS_BUSY_MASK, 0u) << "只寫 IRQ_EN 不會啟動";
}

TEST(NpuDevice, UnlistedAddressesReadZeroAndIgnoreWrites) {
    Fixture f;
    for (uint32_t off : {0x02Cu, 0x04Cu, 0x058u, 0x100u, 0xFFCu}) {
        f.wr(off, 0x12345678u);
        EXPECT_EQ(f.rd(off), 0u) << std::hex << off;
    }
}

TEST(NpuDevice, OnlyAlignedWordAccess) {
    Fixture f;
    uint32_t v = 0;
    EXPECT_EQ(f.dev.read(NPU_IN_H_OFFSET, 1, v), MemResult::AccessFault);
    EXPECT_EQ(f.dev.read(NPU_IN_H_OFFSET, 2, v), MemResult::AccessFault);
    EXPECT_EQ(f.dev.read(NPU_IN_H_OFFSET + 2, 4, v), MemResult::AccessFault);
    EXPECT_EQ(f.dev.write(NPU_IN_H_OFFSET, 2, 5), MemResult::AccessFault);
    EXPECT_EQ(f.dev.write(NPU_IN_H_OFFSET + 1, 4, 5), MemResult::AccessFault);
    EXPECT_EQ(f.rd(NPU_IN_H_OFFSET), 0u) << "存取錯誤時暫存器不變";
}

TEST(NpuDevice, ConfigReportsTheBuiltHardware) {
    npu::NpuConfig cfg;
    cfg.ibuf = 2048;
    cfg.wbuf = 1536;             // 1.5 KiB → 1（無條件捨去）
    cfg.acc_rows = 64;
#ifndef BITEXACT_TEST_RTL_DEVICE
    cfg.n = 4;
    cfg.obuf = 300u * 1024u;     // 300 KiB → 255（夾住）
    const uint32_t n = 4, obuf = 255;
#else  // RTL 的 N 與緩衝區上限編譯時就定了，只能說小一點（test_rtl_engine.cpp 測它拒絕別的）
    cfg.obuf = 4096;
    const uint32_t n = 8, obuf = 4;
#endif
    Fixture f(cfg);
    EXPECT_EQ(f.rd(NPU_CONFIG_OFFSET), n | (2u << 8) | (1u << 16) | (obuf << 24));
    EXPECT_EQ(f.rd(NPU_ACC_ROWS_OFFSET), 64u);
}

// ---------- 一層（規格 7.1、第 10 節） ----------

// 小 CNN 的第 0 層經暫存器啟動：第 396 個週期走完時完成（規格 9.1），輸出和功能模型相同。
TEST(NpuDevice, RunsALayerThroughRegisters) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto img = images().images[0];
    Fixture f;
    f.put(kIn, img.data());
    f.setup(recs[0], img.shape(), model.input_zero_point());
    f.start();
    EXPECT_EQ(f.status(), NPU_STATUS_BUSY_MASK);
    f.ticks(395);
    EXPECT_EQ(f.status(), NPU_STATUS_BUSY_MASK) << "第 395 個週期還沒完成";
    if (kMode == NpuDevice::Mode::Cycle) {  // RTL 在最後 64 個週期一筆一筆寫
        EXPECT_EQ(f.get(kOut, 512), std::vector<int8_t>(512, 0)) << "完成之前不寫輸出";
    }
    f.ticks(1);
    EXPECT_EQ(f.status(), NPU_STATUS_DONE_MASK);
    EXPECT_EQ(f.rd(NPU_CYCLES_OFFSET), 396u);
    EXPECT_EQ(f.rd(NPU_OUT_H_OFFSET), 8u);
    EXPECT_EQ(f.rd(NPU_OUT_W_OFFSET), 8u);
    EXPECT_EQ(f.rd(NPU_OUT_C_OFFSET), 8u);
    const auto& L = model.layers()[0];
    EXPECT_EQ(f.get(kOut, 512), npu::conv2d(img, L.weights, L.bias, L.conv).data());
    f.ticks(1000);
    EXPECT_EQ(f.status(), NPU_STATUS_DONE_MASK) << "完成之後不再變";
    f.wr(NPU_STATUS_OFFSET, NPU_STATUS_DONE_MASK);
    EXPECT_EQ(f.status(), 0u) << "DONE 寫 1 清除";
}

// 整個小 CNN 一層一層經暫存器跑（輸出接下一層的輸入，zero point 照模型傳下去）：
// 最後一層和功能模型相同，CYCLES 加起來是 2609（規格 9.1）。
TEST(NpuDevice, WholeTinyCnnLayerByLayer) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto imgs = images();
    Fixture f;
    for (size_t i = 0; i < 3; ++i) {
        const auto want = model.run(imgs.images[i]);
        f.put(kIn, imgs.images[i].data());
        Shape cur = model.input_shape();
        int zp = model.input_zero_point();
        uint64_t total = 0;
        for (size_t k = 0; k < recs.size(); ++k) {
            f.setup(recs[k], cur, zp);
            f.start();
            uint64_t n = 0;
            while (f.status() & NPU_STATUS_BUSY_MASK) {
                f.dev.tick();
                ASSERT_LT(++n, 100000u);
            }
            ASSERT_EQ(f.status(), NPU_STATUS_DONE_MASK) << "第 " << k << " 層";
            total += f.rd(NPU_CYCLES_OFFSET);
            const auto& L = model.layers()[k];
            cur = Shape{1, static_cast<int>(f.rd(NPU_OUT_H_OFFSET)), static_cast<int>(f.rd(NPU_OUT_W_OFFSET)),
                        static_cast<int>(f.rd(NPU_OUT_C_OFFSET))};
            ASSERT_EQ(cur, want[k].out.shape()) << "第 " << k << " 層";
            const auto out = f.get(kOut, cur.elements());
            ASSERT_EQ(out, want[k].out.data()) << "影像 " << i << " 第 " << k << " 層";
            if (L.type == npu::LayerType::Conv2d || L.type == npu::LayerType::Depthwise ||
                L.type == npu::LayerType::FullyConnected)
                zp = L.conv.output_zero_point;
            f.put(kIn, out);  // 下一層的輸入
        }
        EXPECT_EQ(total, 2609u);
    }
}

#ifndef BITEXACT_TEST_RTL_DEVICE
// 規格第 10 節：DMA 在啟動時讀進層紀錄與輸入、在完成時寫出輸出。
TEST(NpuDevice, ReadsAtStartAndWritesAtCompletion) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto img = images().images[0];
    Fixture f;
    f.put(kIn, img.data());
    f.setup(recs[0], img.shape(), model.input_zero_point());
    f.start();
    f.put(kIn, std::vector<int8_t>(64, 5));                     // 啟動之後改輸入……
    f.put(kRec, std::vector<uint8_t>(recs[0].size(), 0xEE));   // ……也改層紀錄
    f.ticks(396);
    ASSERT_EQ(f.status(), NPU_STATUS_DONE_MASK);
    const auto& L = model.layers()[0];
    EXPECT_EQ(f.get(kOut, 512), npu::conv2d(img, L.weights, L.bias, L.conv).data());
}

#else
// RTL 模式：DMA 在搬運的那個週期讀寫（規格第 10 節）。第 0 層的時間表（規格 9.1）：
//   啟動 0–3、讀紀錄 4–47（等 16，搬 28 筆）、讀輸入 48–71（等 16，搬 8 筆）、計算 72–307、寫輸出 308–387。
// 所以搬完之前改輸入，RTL 用的是新的；搬完之後再改就沒有影響。韌體在 BUSY 時不動這些記憶體，就看不出差別。
TEST(NpuDevice, DmaReadsInTheTransferCycles) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto img = images().images[0];
    const auto& L = model.layers()[0];
    Tensor<int8_t> other(img.shape());
    std::fill(other.data().begin(), other.data().end(), int8_t{5});
    for (const bool before : {true, false}) {
        Fixture f;
        f.put(kIn, img.data());
        f.setup(recs[0], img.shape(), model.input_zero_point());
        f.start();
        f.ticks(before ? 64 : 72);  // 第一筆輸入在週期 64 搬，最後一筆在週期 71
        f.put(kIn, other.data());
        f.ticks(396 - (before ? 64 : 72));
        ASSERT_EQ(f.status(), NPU_STATUS_DONE_MASK);
        EXPECT_EQ(f.get(kOut, 512), npu::conv2d(before ? other : img, L.weights, L.bias, L.conv).data())
            << (before ? "搬之前改：用新的輸入" : "搬完才改：用原本的輸入");
    }
}

// 寫輸出也是一筆一筆：週期 332（等完 16 個週期）寫出第一筆 8 個位元組。
TEST(NpuDevice, DmaWritesInTheTransferCycles) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto img = images().images[0];
    const auto want = model.run(img)[0].out.data();
    Fixture f;
    f.put(kIn, img.data());
    f.setup(recs[0], img.shape(), model.input_zero_point());
    f.put(kOut, std::vector<int8_t>(512, 0x55));
    f.start();
    f.ticks(332);
    EXPECT_EQ(f.get(kOut, 512), std::vector<int8_t>(512, 0x55));
    f.ticks(1);
    const auto got = f.get(kOut, 16);
    EXPECT_TRUE(std::equal(got.begin(), got.begin() + 8, want.begin()));
    EXPECT_EQ(std::vector<int8_t>(got.begin() + 8, got.end()), std::vector<int8_t>(8, 0x55));
}

// 要切塊的層：架構模型切開來算，RTL 回報 ERR_TOO_LARGE（規格第 8 節），而且在位址的檢查之前。
void expect_error(Fixture& f, const char* what, uint32_t code);
TEST(NpuDevice, LayersThatNeedTilingAreRejected) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    npu::NpuConfig cfg;
    cfg.obuf = 256;  // 第 0 層的輸出 512 位元組：架構模型切成兩段（規格 9.2 的例子 D）
    Fixture f(cfg);
    f.setup(recs[0], model.input_shape(), model.input_zero_point());
    expect_error(f, "要切塊", NPU_ERR_TOO_LARGE);
    f.wr(NPU_IN_ADDR_OFFSET, 0);
    expect_error(f, "要切塊、輸入也不在 RAM", NPU_ERR_TOO_LARGE);
}

// 中止在每一段都要乾淨：換下一層時答案與時間都不受影響。
TEST(NpuDevice, SoftResetAnywhereThenRunAgain) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto img = images().images[0];
    const auto want = model.run(img)[0].out.data();
    Fixture f;
    for (const uint64_t at : {0u, 2u, 10u, 40u, 60u, 70u, 100u, 200u, 310u, 350u, 387u}) {  // 五段裡各挑幾個
        f.put(kIn, img.data());
        f.setup(recs[0], img.shape(), model.input_zero_point());
        f.start();
        f.ticks(at);
        f.wr(NPU_CTRL_OFFSET, NPU_CTRL_SOFT_RESET_MASK);
        f.ticks(3);
        f.put(kOut, std::vector<int8_t>(512, 0));
        f.setup(recs[0], img.shape(), model.input_zero_point());
        f.start();
        f.ticks(396);
        ASSERT_EQ(f.status(), NPU_STATUS_DONE_MASK) << "在週期 " << at << " 中止之後";
        ASSERT_EQ(f.get(kOut, 512), want) << "在週期 " << at << " 中止之後";
    }
}
#endif

// 功能模型模式：結果一樣，固定 16 個週期完成（規格第 10 節）。
TEST(NpuDevice, FunctionalModeTakes16Cycles) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto img = images().images[0];
    Fixture f({}, NpuDevice::Mode::Functional);
    f.put(kIn, img.data());
    f.setup(recs[0], img.shape(), model.input_zero_point());
    f.start();
    f.ticks(15);
    EXPECT_EQ(f.status(), NPU_STATUS_BUSY_MASK);
    f.ticks(1);
    EXPECT_EQ(f.status(), NPU_STATUS_DONE_MASK);
    EXPECT_EQ(f.rd(NPU_CYCLES_OFFSET), 16u);
    const auto& L = model.layers()[0];
    EXPECT_EQ(f.get(kOut, 512), npu::conv2d(img, L.weights, L.bias, L.conv).data());
}

// ---------- 錯誤（規格 7.2、7.3） ----------

// 啟動、走 C_START − 1 個週期還在忙、再走 1 個週期：BUSY 清除、ERROR 設起、CYCLES = C_START、
// OUT_* 和輸出區都不變。
void expect_error(Fixture& f, const char* what, uint32_t code) {
    const uint32_t out_h = f.rd(NPU_OUT_H_OFFSET);
    f.put(kOut, std::vector<int8_t>(16, 0x55));
    f.start();
    f.ticks(npu::kNpuStartCycles - 1);
    EXPECT_EQ(f.status(), NPU_STATUS_BUSY_MASK) << what;
    f.ticks(1);
    EXPECT_EQ(f.status(), NPU_STATUS_ERROR_MASK) << what;
    EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), code) << what;
    EXPECT_EQ(f.rd(NPU_CYCLES_OFFSET), npu::kNpuStartCycles) << what;
    EXPECT_EQ(f.rd(NPU_OUT_H_OFFSET), out_h) << what << "：OUT_* 不變";
    EXPECT_EQ(f.get(kOut, 16), std::vector<int8_t>(16, 0x55)) << what << "：不寫 RAM";
    f.wr(NPU_STATUS_OFFSET, NPU_STATUS_ERROR_MASK);
    EXPECT_EQ(f.status(), 0u) << what << "：ERROR 寫 1 清除";
    EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), code) << what << "：清 ERROR 不清 ERR_CODE";
}

TEST(NpuDevice, StartChecksInTheSpecOrder) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const Shape in = model.input_shape();
    const int zp = model.input_zero_point();
    {
        Fixture f;  // 先成功跑一層，之後的錯誤不能動到 OUT_*
        f.setup(recs[3], Shape{1, 4, 4, 8}, 0);
        f.start();
        f.ticks(1000);
        ASSERT_EQ(f.status(), NPU_STATUS_DONE_MASK);
        ASSERT_EQ(f.rd(NPU_OUT_H_OFFSET), 4u);

        f.setup(recs[0], in, zp, kRec + 2);  // 1：沒對齊 4 位元組
        expect_error(f, "層紀錄沒對齊", NPU_ERR_ADDR);
        f.wr(NPU_LAYER_ADDR_OFFSET, kRamBase + kRamSize - 4);  // 1：標頭 8 位元組超出 RAM
        expect_error(f, "標頭超出 RAM", NPU_ERR_ADDR);
        f.wr(NPU_LAYER_ADDR_OFFSET, 0x10000000u);  // 1：不在 RAM（console 的位址）
        expect_error(f, "層紀錄不在 RAM", NPU_ERR_ADDR);

        auto bad_type = recs[0];
        bad_type[0] = 9;  // 2：種類 9
        f.setup(bad_type, in, zp);
        expect_error(f, "種類不認得", NPU_ERR_LAYER_TYPE);

        f.put(kRamBase + kRamSize - 16, std::vector<uint8_t>(recs[0].begin(), recs[0].begin() + 16));
        f.wr(NPU_LAYER_ADDR_OFFSET, kRamBase + kRamSize - 16);  // 3：整筆紀錄超出 RAM
        expect_error(f, "紀錄超出 RAM", NPU_ERR_ADDR);

        auto bad_size = recs[0];
        bad_size[4] = static_cast<uint8_t>(bad_size[4] + 1);  // 3：B 多 1
        bad_size.push_back(0);
        f.setup(bad_size, in, zp);
        expect_error(f, "B 和內容不符", NPU_ERR_LAYER_SIZE);
        f.wr(NPU_IN_C_OFFSET, 2);  // 3 在 4 之前：B 錯、C_in 也錯時報 B
        expect_error(f, "B 錯、C_in 也錯", NPU_ERR_LAYER_SIZE);

        f.setup(recs[0], Shape{1, 8, 8, 2}, zp);  // 4：C_in 和 IN_C 不符
        expect_error(f, "C_in 和輸入不符", NPU_ERR_SHAPE);
        f.setup(recs[0], Shape{1, 0, 8, 1}, zp);  // 4：IN_H = 0
        expect_error(f, "IN_H 是 0", NPU_ERR_SHAPE);
        f.setup(recs[0], Shape{1, 1025, 8, 1}, zp);  // 4：IN_H > 1024
        expect_error(f, "IN_H 超過 1024", NPU_ERR_SHAPE);

        // 4 在 5 之前：參數錯（stride 0）而且大到超過上限（1024 × 1024 的輸入、300 個輸出通道）時報 SHAPE。
        f.setup(conv_record(1, 1, 1, 300, 0), Shape{1, 1024, 1024, 1}, 0);
        expect_error(f, "stride 0 而且很大", NPU_ERR_SHAPE);
        f.setup(conv_record(1, 1, 1, 300, 1), Shape{1, 1024, 1024, 1}, 0);
        expect_error(f, "參數對、但超過上限", NPU_ERR_TOO_LARGE);
        // 3 在 4 之前：FH = 0（維度超出範圍）而且 B 和內容不符時報 LAYER_SIZE。
        f.setup(conv_record(0, 3, 1, 8, 1, 4), in, zp);
        expect_error(f, "FH 是 0、B 也錯", NPU_ERR_LAYER_SIZE);
        f.setup(conv_record(0, 3, 1, 8, 1), in, zp);
        expect_error(f, "FH 是 0、B 對", NPU_ERR_SHAPE);

        f.setup(recs[0], in, zp);
        f.wr(NPU_IN_ADDR_OFFSET, kRamBase + kRamSize - 32);  // 6：輸入 64 位元組超出 RAM
        expect_error(f, "輸入超出 RAM", NPU_ERR_ADDR);
        f.setup(recs[0], in, zp);
        f.wr(NPU_OUT_ADDR_OFFSET, kRamBase + kRamSize - 256);  // 6：輸出 512 位元組超出 RAM
        expect_error(f, "輸出超出 RAM", NPU_ERR_ADDR);
    }
    {
        npu::NpuConfig tiny;
        tiny.obuf = 4;  // 5：第 0 層 1 列 × 1 個通道都放不下
        Fixture f(tiny);
        f.setup(recs[0], in, zp);
        expect_error(f, "放不進緩衝區", NPU_ERR_TOO_LARGE);
        f.wr(NPU_IN_ADDR_OFFSET, kRamBase + kRamSize - 32);  // 5 在 6 之前
        expect_error(f, "放不進、輸入也超出 RAM", NPU_ERR_TOO_LARGE);
    }
}

// 累加器超出 int32（規格 7.2）：照常走完總週期，那時 ERROR 設起、不設 DONE，CYCLES 與 OUT_* 照常寫好。
TEST(NpuDevice, OverflowReportsAfterTheFullTime) {
    // 全連接 K = 4、C_out = 1：bias 接近 int32 上限，輸入 127（zp −128）時 4 × 127 × 255 會超出。
    std::vector<uint8_t> rec;
    auto u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) rec.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    u32(6);
    u32(24 + 12 + 4);
    u32(4);           // K
    u32(1);           // C_out
    u32(static_cast<uint32_t>(-128));
    u32(127);
    u32(0);           // 輸出 zp
    float scale = 1.0f;
    uint32_t sbits = 0;
    std::memcpy(&sbits, &scale, 4);
    u32(sbits);
    u32(1u << 30);    // m
    u32(static_cast<uint32_t>(-1));  // s
    u32(0x7FFFFF00u);                // bias
    u32(0x7F7F7F7Fu);                // 權重 127 × 4
    Fixture f;
    f.put(kIn, std::vector<int8_t>{127, 127, 127, 127});
    f.setup(rec, Shape{1, 1, 1, 4}, -128);
    f.start();
    // 時間只看形狀：1 + 4 + 計算 G(1, 4, 1) + 寫 1 位元組。
    const uint32_t T = 4 + (16 + (8 + 40 + 7) / 8) + (16 + 1) + (2 + 1 * (1 * (3 * 8 + 1 - 2) + 1 + 6)) + (16 + 1);
    f.ticks(T - 1);
    EXPECT_EQ(f.status(), NPU_STATUS_BUSY_MASK);
    f.ticks(1);
    EXPECT_EQ(f.status(), NPU_STATUS_ERROR_MASK);
    EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), NPU_ERR_OVERFLOW);
    EXPECT_EQ(f.rd(NPU_CYCLES_OFFSET), T);
    EXPECT_EQ(f.rd(NPU_OUT_C_OFFSET), 1u);
}

// ---------- 忙碌時的規則（規格 7.1） ----------

TEST(NpuDevice, StartWhileBusyIsAnErrorButTheLayerFinishes) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto img = images().images[0];
    Fixture f;
    f.put(kIn, img.data());
    f.setup(recs[0], img.shape(), model.input_zero_point());
    f.start();
    f.ticks(10);
    f.wr(NPU_IN_H_OFFSET, 3);  // BUSY 時寫設定暫存器沒有作用
    EXPECT_EQ(f.rd(NPU_IN_H_OFFSET), 8u);
    f.start();  // BUSY 時又寫 START：當下就是錯誤
    EXPECT_EQ(f.status(), NPU_STATUS_BUSY_MASK | NPU_STATUS_ERROR_MASK);
    EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), NPU_ERR_BUSY);
    f.ticks(396 - 10);
    EXPECT_EQ(f.status(), NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK) << "正在算的層照樣完成";
    EXPECT_EQ(f.rd(NPU_CYCLES_OFFSET), 396u);
    const auto& L = model.layers()[0];
    EXPECT_EQ(f.get(kOut, 512), npu::conv2d(img, L.weights, L.bias, L.conv).data());
    // 不在 BUSY 時 START：先清 DONE 與 ERROR（ERR_CODE 不清）。
    f.start();
    EXPECT_EQ(f.status(), NPU_STATUS_BUSY_MASK);
    EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), NPU_ERR_BUSY);
}

TEST(NpuDevice, SoftResetAbortsTheLayer) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto img = images().images[0];
    Fixture f;
    f.put(kIn, img.data());
    f.setup(recs[0], img.shape(), model.input_zero_point());
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_IRQ_EN_MASK | NPU_CTRL_START_MASK);
    f.ticks(5);
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_SOFT_RESET_MASK);
    for (const Reg& r : kRegs) EXPECT_EQ(f.rd(r.offset), r.reset) << r.name << "：回到重置值";
    f.ticks(1000);
    EXPECT_EQ(f.status(), 0u) << "中止的層不會完成";
    EXPECT_EQ(f.get(kOut, 512), std::vector<int8_t>(512, 0)) << "也不會寫輸出";
    // 同一次寫入 SOFT_RESET 與 START：只做 SOFT_RESET。
    f.setup(recs[0], img.shape(), model.input_zero_point());
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_SOFT_RESET_MASK | NPU_CTRL_START_MASK);
    EXPECT_EQ(f.status(), 0u);
    EXPECT_EQ(f.rd(NPU_LAYER_ADDR_OFFSET), 0u);
}

// DMA 的每一個位元組都要存取得到：範圍在「RAM」裡但匯流排上沒有裝置（或裝置拒收），
// 啟動時就報 ERR_ADDR（規格 7.2 第 6 步），不會默默讀到 0、丟掉寫入。
TEST(NpuDevice, DmaRangeMustBeReachable) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    bitexact::Ram ram(kRamSize);
    bitexact::SystemBus bus;
    bus.map(kRamBase, ram);
    const auto engine = make_engine();
    NpuDevice dev(bus, kRamBase, 2 * kRamSize, {}, kMode, engine.get());  // 宣告的 RAM 比匯流排上的大一倍
    auto wr = [&](uint32_t off, uint32_t v) { ASSERT_EQ(dev.write(off, 4, v), MemResult::Ok); };
    auto rd = [&](uint32_t off) {
        uint32_t v = 0;
        EXPECT_EQ(dev.read(off, 4, v), MemResult::Ok);
        return v;
    };
    for (size_t i = 0; i < recs[3].size(); ++i) ASSERT_EQ(bus.write(kRec + static_cast<uint32_t>(i), 1, recs[3][i]), MemResult::Ok);
    for (const uint32_t out : {kOut, kRamBase + kRamSize + 0x100}) {
        for (const uint32_t in : {kIn, kRamBase + kRamSize + 0x100}) {
            wr(NPU_LAYER_ADDR_OFFSET, kRec);
            wr(NPU_IN_ADDR_OFFSET, in);
            wr(NPU_OUT_ADDR_OFFSET, out);
            wr(NPU_IN_H_OFFSET, 4);
            wr(NPU_IN_W_OFFSET, 4);
            wr(NPU_IN_C_OFFSET, 8);
            wr(NPU_CTRL_OFFSET, NPU_CTRL_START_MASK);
            for (int k = 0; k < 1000; ++k) dev.tick();
            const bool reachable = in == kIn && out == kOut;
            EXPECT_EQ(rd(NPU_STATUS_OFFSET), reachable ? NPU_STATUS_DONE_MASK : NPU_STATUS_ERROR_MASK)
                << std::hex << "in " << in << " out " << out;
            if (!reachable) {
                EXPECT_EQ(rd(NPU_ERR_CODE_OFFSET), NPU_ERR_ADDR);
                EXPECT_EQ(rd(NPU_CYCLES_OFFSET), npu::kNpuStartCycles);
            }
        }
    }
}

// ---------- DMA 視窗（規格 7.5，Step 50） ----------

// 記下 DMA 碰過的最低與最高的位址，再轉給真的匯流排。
class RecordingBus : public bitexact::Bus {
  public:
    explicit RecordingBus(bitexact::Bus& to) : to_(to) {}
    MemResult read(uint32_t addr, unsigned size, uint32_t& value) override {
        note(addr, size);
        return to_.read(addr, size, value);
    }
    MemResult write(uint32_t addr, unsigned size, uint32_t value) override {
        note(addr, size);
        return to_.write(addr, size, value);
    }
    uint32_t lowest = 0xFFFFFFFFu, highest = 0;

  private:
    void note(uint32_t addr, unsigned size) {
        lowest = std::min(lowest, addr);
        highest = std::max(highest, addr + size - 1);
    }
    bitexact::Bus& to_;
};

// 小 CNN 的第 0 層（紀錄 220 位元組、輸入 64、輸出 512），三樣東西照指定的順序緊緊排在一起。
struct WindowFixture {
    enum What { Record, Input, Output };
    explicit WindowFixture(const std::vector<What>& order)
        : ram(kRamSize), engine(make_engine()), dma(bus), dev(dma, kRamBase, kRamSize, {}, kMode, engine.get()) {
        bus.map(kRamBase, ram);
        // 整塊 RAM 先填滿 0x55：之後少了哪一個位元組、多寫了哪一個，都看得出來。
        for (uint32_t i = 0; i < kRamSize; i += 4) EXPECT_EQ(bus.write(kRamBase + i, 4, 0x55555555u), MemResult::Ok);
        const auto model = npu::Model::load(kModel);
        const auto rec = records(kModel)[0];
        const auto img = images().images[0];
        want = model.run(img)[0].out.data();
        EXPECT_EQ(rec.size(), 220u);
        const uint32_t size[] = {220, 64, 512};
        uint32_t at = first = kRamBase + 0x1000;
        for (const What w : order) {
            addr[w] = at;
            at += size[w];
        }
        last = at - 1;
        for (uint32_t i = 0; i < 220; ++i) EXPECT_EQ(bus.write(addr[Record] + i, 1, rec[i]), MemResult::Ok);
        for (uint32_t i = 0; i < 64; ++i) EXPECT_EQ(bus.write(addr[Input] + i, 1, static_cast<uint8_t>(img.data()[i])), MemResult::Ok);
        zp = static_cast<uint32_t>(model.input_zero_point()) & 0xFFu;
        before = memory();
    }
    void wr(uint32_t off, uint32_t v) { EXPECT_EQ(dev.write(off, 4, v), MemResult::Ok); }
    uint32_t rd(uint32_t off) {
        uint32_t v = 0;
        EXPECT_EQ(dev.read(off, 4, v), MemResult::Ok);
        return v;
    }
    // 設好視窗、跑一層、回傳 STATUS。
    uint32_t run(uint32_t base, uint32_t limit) {
        wr(NPU_DMA_BASE_OFFSET, base);
        wr(NPU_DMA_LIMIT_OFFSET, limit);
        wr(NPU_LAYER_ADDR_OFFSET, addr[Record]);
        wr(NPU_IN_ADDR_OFFSET, addr[Input]);
        wr(NPU_OUT_ADDR_OFFSET, addr[Output]);
        wr(NPU_IN_H_OFFSET, 8);
        wr(NPU_IN_W_OFFSET, 8);
        wr(NPU_IN_C_OFFSET, 1);
        wr(NPU_IN_ZP_OFFSET, zp);
        wr(NPU_CTRL_OFFSET, NPU_CTRL_START_MASK);
        for (int i = 0; i < 1000; ++i) dev.tick();
        return rd(NPU_STATUS_OFFSET);
    }
    std::vector<uint32_t> memory() {
        std::vector<uint32_t> m(kRamSize / 4);
        for (uint32_t i = 0; i < m.size(); ++i) EXPECT_EQ(bus.read(kRamBase + 4 * i, 4, m[i]), MemResult::Ok);
        return m;
    }
    std::vector<int8_t> output() {
        std::vector<int8_t> out(512);
        for (uint32_t i = 0; i < 512; ++i) {
            uint32_t v = 0;
            EXPECT_EQ(bus.read(addr[Output] + i, 1, v), MemResult::Ok);
            out[i] = static_cast<int8_t>(static_cast<uint8_t>(v));
        }
        return out;
    }

    bitexact::Ram ram;
    bitexact::SystemBus bus;
    std::unique_ptr<npu::LayerEngine> engine;
    RecordingBus dma;
    NpuDevice dev;
    uint32_t addr[3] = {}, first = 0, last = 0, zp = 0;
    std::vector<int8_t> want;
    std::vector<uint32_t> before;
};

// 三樣東西輪流排在最前面與最後面：視窗剛好貼齊就成功，少一個位元組就拒絕，而且記憶體一個位元組都沒變。
TEST(NpuDmaWindow, ExactlyFitsOrIsRefused) {
    using W = WindowFixture;
    const char* names[] = {"層紀錄", "輸入", "輸出"};
    for (const auto& order : std::vector<std::vector<W::What>>{
             {W::Record, W::Input, W::Output}, {W::Output, W::Record, W::Input}, {W::Record, W::Output, W::Input},
             {W::Input, W::Output, W::Record}}) {
        // 輸出 512、輸入 64、紀錄 220 都是 4 的倍數，所以紀錄在哪裡都對齊。
        {
            W f(order);
            EXPECT_EQ(f.run(f.first, f.last), NPU_STATUS_DONE_MASK) << "剛好貼齊";
            EXPECT_EQ(f.output(), f.want);
            EXPECT_EQ(f.rd(NPU_CYCLES_OFFSET), 396u) << "視窗不花時間";
            EXPECT_EQ(f.dma.lowest, f.first) << "DMA 碰到的，剛好就是這三樣東西";
            EXPECT_EQ(f.dma.highest, f.last);
            EXPECT_EQ(f.rd(NPU_DMA_BASE_OFFSET), f.first) << "做完之後視窗還在";
            EXPECT_EQ(f.rd(NPU_DMA_LIMIT_OFFSET), f.last);
        }
        struct { uint32_t base, limit; const char* what; } cuts[] = {{1, 0, names[order.front()]}, {0, 1, names[order.back()]}};
        for (const auto& cut : cuts) {
            W f(order);
            EXPECT_EQ(f.run(f.first + cut.base, f.last - cut.limit), NPU_STATUS_ERROR_MASK) << cut.what << "超出一個位元組";
            EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), NPU_ERR_ADDR) << cut.what;
            EXPECT_EQ(f.rd(NPU_CYCLES_OFFSET), npu::kNpuStartCycles) << cut.what;
            EXPECT_EQ(f.memory(), f.before) << cut.what << "：記憶體沒有動";
            if (f.dma.lowest <= f.dma.highest) {
                EXPECT_GE(f.dma.lowest, f.first + cut.base) << cut.what << "：視窗外面連讀都沒有讀";
                EXPECT_LE(f.dma.highest, f.last - cut.limit) << cut.what;
            }
        }
    }
}

// 層紀錄分兩段讀（先標頭、再內容）：只有標頭在視窗裡，內容一樣不能讀。起點比終點大：什麼都不能碰。
TEST(NpuDmaWindow, HeaderInsideIsNotEnough) {
    using W = WindowFixture;
    const std::vector<W::What> order = {W::Input, W::Output, W::Record};
    for (const uint32_t bytes : {0u, 4u, 7u, 8u, 9u, 219u}) {
        W f(order);
        EXPECT_EQ(f.run(f.first, f.addr[W::Record] + bytes - 1), NPU_STATUS_ERROR_MASK) << bytes;
        EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), NPU_ERR_ADDR) << bytes;
        EXPECT_EQ(f.dma.lowest <= f.dma.highest, bytes >= 8) << bytes << "：整個標頭都在裡面才讀";
        if (bytes >= 8) {
            EXPECT_EQ(f.dma.highest, f.addr[W::Record] + 7) << bytes << "：只讀了標頭";
        }
    }
    W f(order);
    EXPECT_EQ(f.run(f.last, f.first), NPU_STATUS_ERROR_MASK);
    EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), NPU_ERR_ADDR);
    EXPECT_GT(f.dma.lowest, f.dma.highest) << "一次都沒有碰";
    EXPECT_EQ(f.run(0, 0xFFFFFFFFu), NPU_STATUS_DONE_MASK) << "打開之後又可以了";
    EXPECT_EQ(f.output(), f.want);
}

// 視窗只會更嚴，不會更鬆：打開到最大，不在 RAM 裡的仍然不行。
TEST(NpuDmaWindow, OpenWindowStillChecksTheRam) {
    WindowFixture f({WindowFixture::Record, WindowFixture::Input, WindowFixture::Output});
    f.addr[WindowFixture::Output] = kRamBase + kRamSize - 511;
    EXPECT_EQ(f.run(0, 0xFFFFFFFFu), NPU_STATUS_ERROR_MASK);
    EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), NPU_ERR_ADDR);
    bitexact::Ram other(0x1000);  // 匯流排上有別的裝置：讀寫得到，但不是 RAM，NPU 不准碰
    f.bus.map(0x20000000u, other);
    f.addr[WindowFixture::Output] = 0x20000000u;
    EXPECT_EQ(f.run(0, 0xFFFFFFFFu), NPU_STATUS_ERROR_MASK);
    EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), NPU_ERR_ADDR);
    f.addr[WindowFixture::Output] = 0xFFFFFF00u;  // 加上 512 會繞回 0
    EXPECT_EQ(f.run(0, 0xFFFFFFFFu), NPU_STATUS_ERROR_MASK);
    EXPECT_EQ(f.rd(NPU_ERR_CODE_OFFSET), NPU_ERR_ADDR);
    EXPECT_EQ(f.memory(), f.before);
}

// 檢查與使用之間沒有空隙：啟動之後才把 RAM 裡的層紀錄改掉（種類、長度、形狀都改），DMA 照樣只碰檢查過的範圍。
TEST(NpuDmaWindow, ChangingTheRecordAfterStartCannotEscape) {
    using W = WindowFixture;
    W f({W::Record, W::Input, W::Output});
    f.wr(NPU_DMA_BASE_OFFSET, f.first);
    f.wr(NPU_DMA_LIMIT_OFFSET, f.last);
    f.wr(NPU_LAYER_ADDR_OFFSET, f.addr[W::Record]);
    f.wr(NPU_IN_ADDR_OFFSET, f.addr[W::Input]);
    f.wr(NPU_OUT_ADDR_OFFSET, f.addr[W::Output]);
    f.wr(NPU_IN_H_OFFSET, 8);
    f.wr(NPU_IN_W_OFFSET, 8);
    f.wr(NPU_IN_C_OFFSET, 1);
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_START_MASK);
    for (uint32_t i = 0; i < 40; i += 4) EXPECT_EQ(f.bus.write(f.addr[W::Record] + i, 4, 0x00000400u), MemResult::Ok);
    for (int i = 0; i < 1000; ++i) f.dev.tick();
    EXPECT_EQ(f.rd(NPU_STATUS_OFFSET), NPU_STATUS_DONE_MASK);
    EXPECT_EQ(f.dma.lowest, f.first);
    EXPECT_EQ(f.dma.highest, f.last);
}

// 忙的時候改視窗沒有作用（這一層已經檢查過了）；SOFT_RESET 之後回到全部都可以。
TEST(NpuDmaWindow, FrozenWhileBusyAndOpenAfterReset) {
    WindowFixture f({WindowFixture::Record, WindowFixture::Input, WindowFixture::Output});
    ASSERT_EQ(f.run(f.first, f.last), NPU_STATUS_DONE_MASK);
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_START_MASK);
    f.dev.tick();
    ASSERT_EQ(f.rd(NPU_STATUS_OFFSET), NPU_STATUS_BUSY_MASK);
    f.wr(NPU_DMA_BASE_OFFSET, 0x1234);
    f.wr(NPU_DMA_LIMIT_OFFSET, 0x5678);
    EXPECT_EQ(f.rd(NPU_DMA_BASE_OFFSET), f.first);
    EXPECT_EQ(f.rd(NPU_DMA_LIMIT_OFFSET), f.last);
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_SOFT_RESET_MASK);
    EXPECT_EQ(f.rd(NPU_DMA_BASE_OFFSET), 0u);
    EXPECT_EQ(f.rd(NPU_DMA_LIMIT_OFFSET), 0xFFFFFFFFu);
}

}  // namespace


// ---------- 中斷線（規格 7.4，Step 18） ----------

namespace {

TEST(NpuDevice, IrqIsALevelOfIrqEnAndDoneOrError) {
    const auto model = npu::Model::load(kModel);
    const auto recs = records(kModel);
    const auto img = images().images[0];
    Fixture f({}, NpuDevice::Mode::Functional);
    f.put(kIn, img.data());
    f.setup(recs[0], img.shape(), model.input_zero_point());
    EXPECT_FALSE(f.dev.irq());
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_IRQ_EN_MASK | NPU_CTRL_START_MASK);
    EXPECT_EQ(f.rd(NPU_CTRL_OFFSET), NPU_CTRL_IRQ_EN_MASK) << "START 讀回 0、IRQ_EN 留著";
    f.ticks(15);
    EXPECT_FALSE(f.dev.irq()) << "BUSY 時沒有中斷";
    f.ticks(1);
    EXPECT_TRUE(f.dev.irq()) << "DONE 拉起中斷線";
    f.ticks(5);
    EXPECT_TRUE(f.dev.irq()) << "位準：沒清就一直在";
    f.wr(NPU_CTRL_OFFSET, 0);
    EXPECT_FALSE(f.dev.irq()) << "IRQ_EN = 0 遮住";
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_IRQ_EN_MASK);
    EXPECT_TRUE(f.dev.irq());
    f.wr(NPU_STATUS_OFFSET, NPU_STATUS_DONE_MASK);
    EXPECT_FALSE(f.dev.irq()) << "寫 1 清 DONE 之後放開";
}

TEST(NpuDevice, ErrorAlsoRaisesTheIrqAndSoftResetDropsIt) {
    Fixture f({}, NpuDevice::Mode::Functional);
    f.setup(conv_record(3, 3, 1, 8, 1), Shape{1, 8, 8, 2}, 0);  // C_in 不符：ERR_SHAPE
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_IRQ_EN_MASK | NPU_CTRL_START_MASK);
    f.ticks(npu::kNpuStartCycles);
    EXPECT_EQ(f.status(), NPU_STATUS_ERROR_MASK);
    EXPECT_TRUE(f.dev.irq()) << "ERROR 也拉起中斷線";
    f.wr(NPU_CTRL_OFFSET, NPU_CTRL_SOFT_RESET_MASK);
    EXPECT_FALSE(f.dev.irq()) << "SOFT_RESET 清掉 IRQ_EN 與狀態";
}

}  // namespace
