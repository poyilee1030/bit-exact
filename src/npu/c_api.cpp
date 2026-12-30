// NPU 模型的 C 介面（Step 45）。說明在 include/bitexact/npu/c_api.h。
//
// 這裡是 C++ 與 C 的邊界：例外不能越過去（C 那一側沒有人接，整個程式會被中止），所以每一個函式都先接住。
#include "bitexact/npu/c_api.h"

#include <exception>
#include <string>

#include "bitexact/npu/device.h"
#include "bitexact/npu/regs.h"

namespace {

using bitexact::MemResult;

// NpuDevice 只認得 Bus；把它的每一次讀寫轉成使用者給的函式。
class CallbackBus : public bitexact::Bus {
  public:
    CallbackBus(bx_npu_dma dma, void* opaque) : dma_(dma), opaque_(opaque) {}
    MemResult read(uint32_t addr, unsigned size, uint32_t& value) override {
        uint8_t b[4] = {};
        if (dma_(opaque_, addr, b, size, 0) != 0) return MemResult::AccessFault;
        value = uint32_t{b[0]} | uint32_t{b[1]} << 8 | uint32_t{b[2]} << 16 | uint32_t{b[3]} << 24;
        return MemResult::Ok;
    }
    MemResult write(uint32_t addr, unsigned size, uint32_t value) override {
        uint8_t b[4] = {static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value >> 16),
                        static_cast<uint8_t>(value >> 24)};
        return dma_(opaque_, addr, b, size, 1) == 0 ? MemResult::Ok : MemResult::AccessFault;
    }

  private:
    bx_npu_dma dma_;
    void* opaque_;
};

}  // namespace

struct bx_npu {
    CallbackBus bus;
    bitexact::npu::NpuDevice dev;
    std::string error;
    bx_npu(uint32_t ram_base, uint32_t ram_size, bx_npu_dma dma, void* opaque)
        : bus(dma, opaque), dev(bus, ram_base, ram_size) {}
};

namespace {

// 執行 f；丟出來的例外變成 BX_NPU_BROKEN，原因記下來。
template <class F>
int guarded(bx_npu* n, F f) noexcept {
    try {
        return f() == MemResult::Ok ? BX_NPU_OK : BX_NPU_FAULT;
    } catch (const std::exception& e) {
        try { n->error = e.what(); } catch (...) {}  // 連記下來的記憶體都沒有：至少回傳值是對的
    } catch (...) {
        try { n->error = "unknown C++ exception"; } catch (...) {}
    }
    return BX_NPU_BROKEN;
}

bx_npu* create(uint32_t ram_base, uint32_t ram_size, bx_npu_dma dma, void* opaque) noexcept {
    try {
        return new bx_npu(ram_base, ram_size, dma, opaque);
    } catch (...) {
        return nullptr;
    }
}
void destroy(bx_npu* n) noexcept { delete n; }
int read(bx_npu* n, uint32_t offset, unsigned size, uint32_t* value) noexcept {
    return guarded(n, [&] { return n->dev.read(offset, size, *value); });
}
int write(bx_npu* n, uint32_t offset, unsigned size, uint32_t value) noexcept {
    return guarded(n, [&] { return n->dev.write(offset, size, value); });
}
int irq(const bx_npu* n) noexcept { return n->dev.irq(); }
uint64_t cycles_to_event(const bx_npu* n) noexcept { return n->dev.cycles_to_event(); }
int run_to_event(bx_npu* n) noexcept {
    return guarded(n, [&] { return n->dev.run_to_event(), MemResult::Ok; });
}
// 硬體的重設和 CTRL.SOFT_RESET 做的事相同（規格 7.1）。
int reset(bx_npu* n) noexcept { return write(n, NPU_CTRL_OFFSET, 4, NPU_CTRL_SOFT_RESET_MASK); }
const char* error(const bx_npu* n) noexcept { return n->error.c_str(); }

constexpr bx_npu_api kApi = {BX_NPU_API_VERSION, create, destroy, read, write, irq, cycles_to_event, run_to_event, reset, error};

}  // namespace

__attribute__((visibility("default"))) const bx_npu_api* bx_npu_get_api(void) { return &kApi; }
