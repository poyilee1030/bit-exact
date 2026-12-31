// NPU 的 C 介面（Step 45）：和直接用 NpuDevice 一模一樣；C++ 的例外不會越過它。
#include "bitexact/npu/c_api.h"

#include <gtest/gtest.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <vector>

#include "bitexact/bus.h"
#include "bitexact/elf.h"
#include "bitexact/npu/device.h"
#include "bitexact/npu/regs.h"
#include "bitexact/ram.h"
#include "bitexact/system.h"

using bitexact::MemResult;

namespace {

constexpr uint32_t kRamBase = 0x80000000u;
constexpr uint32_t kRamSize = 64u * 1024u;
constexpr uint32_t kRec = kRamBase + 0x100, kIn = kRamBase + 0x4000, kOut = kRamBase + 0x8000;

int code(MemResult r) { return r == MemResult::Ok ? BX_NPU_OK : BX_NPU_FAULT; }

// 使用者那一側：一塊 RAM，和給 NPU 用的 DMA 函式。
struct Host {
    std::vector<uint8_t> ram = std::vector<uint8_t>(kRamSize);
    bool broken = false;
    static int dma(void* opaque, uint32_t addr, void* data, uint32_t size, int is_write) {
        Host& h = *static_cast<Host*>(opaque);
        if (h.broken) throw std::runtime_error("the host fell over");
        const uint32_t at = addr - kRamBase;
        if (at >= kRamSize || size > kRamSize - at) return 1;
        if (is_write) std::memcpy(&h.ram[at], data, size);
        else std::memcpy(data, &h.ram[at], size);
        return 0;
    }
};

// 同一件事做兩遍：經 C 介面，和直接用 NpuDevice。
struct Pair {
    const bx_npu_api* api = bx_npu_get_api();
    Host host;
    bx_npu* c = api->create(kRamBase, kRamSize, Host::dma, &host);
    bitexact::Ram ram{kRamSize};
    bitexact::SystemBus bus;
    bitexact::npu::NpuDevice ref{bus, kRamBase, kRamSize};
    Pair() { bus.map(kRamBase, ram); }
    ~Pair() { api->destroy(c); }
    Pair(const Pair&) = delete;
    Pair& operator=(const Pair&) = delete;

    void load(uint32_t addr, const std::vector<uint8_t>& bytes) {
        for (size_t i = 0; i < bytes.size(); ++i) {
            host.ram[addr - kRamBase + i] = bytes[i];
            ASSERT_EQ(ram.write(addr - kRamBase + static_cast<uint32_t>(i), 1, bytes[i]), MemResult::Ok);
        }
    }
    void write(uint32_t off, uint32_t v, unsigned size = 4) {
        ASSERT_EQ(api->write(c, off, size, v), code(ref.write(off, size, v))) << std::hex << off;
    }
    // 小 CNN 的第 0 層（8×8 的輸入）：真的會算完。
    void setup() {
        for (const auto& [off, v] : {std::pair{NPU_LAYER_ADDR_OFFSET, kRec}, {NPU_IN_ADDR_OFFSET, kIn}, {NPU_OUT_ADDR_OFFSET, kOut},
                                     {NPU_IN_H_OFFSET, 8u}, {NPU_IN_W_OFFSET, 8u}, {NPU_IN_C_OFFSET, 1u}, {NPU_IN_ZP_OFFSET, 0x80u}})
            write(off, v);
    }
};

std::vector<uint8_t> first_layer() {
    std::ifstream f(BITEXACT_MODEL_DIR "/tiny_cnn.bin", std::ios::binary);
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint32_t size = 0;
    std::memcpy(&size, b.data() + 32 + 4, 4);
    return {b.begin() + 32, b.begin() + 32 + 8 + size};
}

TEST(NpuCApi, VersionMatchesTheHeader) { EXPECT_EQ(bx_npu_get_api()->version, BX_NPU_API_VERSION); }

// 亂按 20 萬次：讀、寫（含錯的寬度與沒對齊的位移）、啟動、重設、走到做完；每一次的回傳值、讀到的值、中斷線、剩幾個週期都相同。
TEST(NpuCApi, RandomTrafficMatchesTheDevice) {
    Pair p;
    std::mt19937 gen(45);
    auto rnd = [&gen](uint32_t n) { return static_cast<uint32_t>(gen()) % n; };
    p.load(kRec, first_layer());
    std::vector<uint8_t> input(8 * 8);
    for (uint8_t& x : input) x = static_cast<uint8_t>(gen());
    p.load(kIn, input);
    p.setup();
    int done = 0, faults = 0, resets = 0;
    for (int step = 0; step < 200000; ++step) {
        const uint32_t r = rnd(1000);
        if (r < 4) {
            p.write(NPU_CTRL_OFFSET, NPU_CTRL_START_MASK | (rnd(2) ? NPU_CTRL_IRQ_EN_MASK : 0));
        } else if (r < 6) {
            ++resets;
            if (r == 4) {
                ASSERT_EQ(p.api->reset(p.c), BX_NPU_OK);
                ASSERT_EQ(p.ref.write(NPU_CTRL_OFFSET, 4, NPU_CTRL_SOFT_RESET_MASK), MemResult::Ok);
            } else {
                p.write(NPU_CTRL_OFFSET, NPU_CTRL_SOFT_RESET_MASK | rnd(4));
            }
            p.setup();
        } else if (r < 30) {
            done += p.ref.busy() && p.ref.cycles_to_event() > bitexact::npu::kNpuStartCycles;  // 啟動時就被拒絕的不算
            ASSERT_EQ(p.api->run_to_event(p.c), BX_NPU_OK);
            p.ref.run_to_event();
        } else {
            const unsigned size = rnd(8) ? 4 : 1u << rnd(2);
            const uint32_t off = size == 4 && rnd(8) ? rnd(24) * 4 : rnd(0x1000);
            if (r < 200 && (off < NPU_LAYER_ADDR_OFFSET || off > NPU_IN_ZP_OFFSET)) {  // 層的設定留著，才算得完
                uint32_t v = off == NPU_CTRL_OFFSET ? rnd(4) & NPU_CTRL_IRQ_EN_MASK : static_cast<uint32_t>(gen());
                // DMA 視窗大多打開：亂寫的值幾乎都把 RAM 擋在外面，之後每一層都會被拒絕。
                if (off == NPU_DMA_BASE_OFFSET && rnd(8)) v = 0;
                if (off == NPU_DMA_LIMIT_OFFSET && rnd(8)) v = 0xFFFFFFFFu;
                p.write(off, v, size);
            } else {
                uint32_t got = 0, want = 0;
                const int rc = p.api->read(p.c, off, size, &got);
                ASSERT_EQ(rc, code(p.ref.read(off, size, want))) << "第 " << step << " 次，讀 0x" << std::hex << off;
                ASSERT_EQ(got, want) << "第 " << step << " 次，讀 0x" << std::hex << off;
                faults += rc == BX_NPU_FAULT;
            }
        }
        ASSERT_EQ(p.api->irq(p.c) != 0, p.ref.irq()) << "第 " << step << " 次之後的中斷線";
        ASSERT_EQ(p.api->cycles_to_event(p.c), p.ref.cycles_to_event()) << "第 " << step << " 次之後";
    }
    EXPECT_GT(done, 400);  // 真的算完過、碰過存取錯誤與重設，上面的比較才有意義；視窗老是關著的話不到 300
    EXPECT_GT(faults, 1000);
    EXPECT_GT(resets, 100);
    for (uint32_t a = 0; a < kRamSize; ++a) {
        uint32_t want = 0;
        ASSERT_EQ(p.ram.read(a, 1, want), MemResult::Ok);
        ASSERT_EQ(p.host.ram[a], want) << "DMA 寫出的內容，位移 0x" << std::hex << a;
    }
}

// 使用者給的 DMA 說「那裡沒有東西」：和匯流排回報存取錯誤一樣，是 ERR_ADDR，不是當掉。
TEST(NpuCApi, DmaFailureIsAnAddressError) {
    Pair p;
    const bx_npu_api* api = p.api;
    p.setup();
    bx_npu* npu = api->create(kRamBase, 2 * kRamSize, Host::dma, &p.host);  // 以為 RAM 比實際的大
    ASSERT_EQ(api->write(npu, NPU_LAYER_ADDR_OFFSET, 4, kRamBase + kRamSize), BX_NPU_OK);
    ASSERT_EQ(api->write(npu, NPU_CTRL_OFFSET, 4, NPU_CTRL_START_MASK), BX_NPU_OK);
    ASSERT_EQ(api->run_to_event(npu), BX_NPU_OK);
    uint32_t v = 0;
    ASSERT_EQ(api->read(npu, NPU_ERR_CODE_OFFSET, 4, &v), BX_NPU_OK);
    EXPECT_EQ(v, NPU_ERR_ADDR);
    api->destroy(npu);
}

// C++ 的例外停在介面裡：回傳 BROKEN、說得出原因，不會穿過去把整個程式中止。
TEST(NpuCApi, ExceptionsStopAtTheBoundary) {
    Pair p;
    p.setup();
    p.host.broken = true;
    EXPECT_EQ(p.api->write(p.c, NPU_CTRL_OFFSET, 4, NPU_CTRL_START_MASK), BX_NPU_BROKEN);
    EXPECT_STREQ(p.api->error(p.c), "the host fell over");
}

// 存取錯誤經核心的指令看得到（QEMU 的板子也跑同一支，tests/test_qemu_board.sh）。
TEST(NpuCApi, AccessWidthProgramPassesOnTheSimulator) {
    bitexact::System sys;
    sys.load(bitexact::load_elf_file(std::string(BITEXACT_ASM_DIR) + "/npu_access_width.elf"));
    const bitexact::RunResult r = sys.run(1000);
    EXPECT_EQ(r.outcome, bitexact::RunResult::Outcome::Passed) << "第 " << r.test_number << " 項";
}

}  // namespace
