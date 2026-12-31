// 一個週期一個週期走的 NPU 引擎（Step 26）：NpuDevice 不必知道裡面是 Verilator 產生的 RTL。
//
// 這個標頭在 bitexact_core 裡，沒有用到 Verilator：不建 RTL（-DBITEXACT_RTL=OFF）時模擬器照樣建得起來，
// 只是沒有人實作它。實作在 rtl_engine.h。
#pragma once

#include <cstdint>
#include <functional>

#include "bitexact/npu/layer_config.h"
#include "bitexact/npu/mac_array.h"

namespace bitexact::npu {

// 外部記憶體的一個位元組：write = false 讀進 value，true 寫出 value；位址不能存取時回傳 false。
using ByteAccess = std::function<bool(uint32_t addr, bool write, uint8_t& value)>;

// 規格 7.5 的 DMA 視窗：兩端都算在內。預設是全部都可以。
struct DmaWindow {
    uint32_t base = 0, limit = 0xFFFFFFFFu;
};

class LayerEngine {
  public:
    virtual ~LayerEngine() = default;
    // 這個引擎做得出 cfg 說的硬體嗎；做不出來丟 std::invalid_argument。
    virtual void check(const NpuConfig& cfg) const = 0;
    // 按下 start：之後第一次 tick() 是這一層的週期 0。正在跑的時候呼叫是錯的（先 reset()）。
    // 有一段在 window 外面時，引擎自己擋下：C_START 個週期就結束，一次都不呼叫 mem，refused() 是 true。
    virtual void start(const LayerConfig& config, uint32_t record_addr, uint32_t in_addr, uint32_t out_addr, const DmaWindow& window) = 0;
    // 走一個週期；外部記憶體照規格第 9 節計時，搬運的那個週期呼叫 mem。回傳 true 表示這是最後一個週期。
    virtual bool tick(const ByteAccess& mem) = 0;
    virtual bool overflow() const = 0;      // 最後一個週期之後：這一層有累加值超出 int32
    virtual bool refused() const = 0;       // 最後一個週期之後：這一層被視窗擋下，沒有做
    virtual bool memory_fault() const = 0;  // 這一層有一次 mem 回傳 false
    virtual void reset() = 0;               // 中止正在算的層
};

}  // namespace bitexact::npu
