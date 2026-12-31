// NPU 裝置（Step 17）：把 NPU 的模型包成匯流排上的裝置（docs/npu-spec.md 第 6、7、10 節）。
//
// 核心經 MMIO 讀寫它的暫存器（regs.h，由 spec/npu_regs.toml 產生）；寫 CTRL.START 時，NPU 用自己的 DMA
// 經同一條匯流排讀層紀錄與輸入、算完寫回輸出（匯流排的第二個 master）。時間由模擬器的主迴圈推進：
// 核心每走一步，呼叫一次 tick()（規格第 10 節，k = 1）。
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "bitexact/bus.h"
#include "bitexact/device.h"
#include "bitexact/npu/layer_engine.h"
#include "bitexact/npu/mac_array.h"

namespace bitexact::npu {

class NpuDevice : public Device {
  public:
    // Cycle：數值與週期都用架構模型（Step 15、16）；Functional：數值用功能模型，固定 16 個週期完成；
    // Rtl：交給 engine 一個週期一個週期走（Step 26），DMA 在搬運的那個週期讀寫 RAM。
    enum class Mode { Cycle, Functional, Rtl };

    // engine：只有 Mode::Rtl 用，不能是 nullptr；由呼叫者保管，活得比裝置久。
    // dma：NPU 的 DMA 用來讀寫 RAM 的匯流排；[ram_base, ram_base + ram_size) 是規格 7.2 說的「RAM」。
    NpuDevice(Bus& dma, uint32_t ram_base, uint32_t ram_size, const NpuConfig& cfg = {}, Mode mode = Mode::Cycle,
              LayerEngine* engine = nullptr);

    uint32_t size() const override;
    // 只接受對齊的 4 位元組存取，其他回報存取錯誤（規格第 6 節）。
    MemResult read(uint32_t offset, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t offset, unsigned size, uint32_t value) override;

    // NPU 前進一個週期。
    void tick();
    // 中斷線（規格 7.4）：IRQ_EN && (DONE || ERROR)。位準訊號，System 每一步之後把它交給核心的 mip.MEIP。
    bool irq() const;
    bool busy() const { return job_.has_value(); }
    // 再走幾個週期會有事發生（做完；RTL 是下一個時脈）。沒在算就是 0。TLM 平台用它排事件，不必每個週期都叫（Step 41）。
    uint64_t cycles_to_event() const { return !job_ ? 0 : job_->engine ? 1 : job_->remaining; }
    // 正在算的這一層依序的每一次搬運；沒有在算、啟動檢查出錯、功能模型、RTL 都是空的。
    // 匯流排會讓它等的平台照著它一筆一筆排，做完呼叫 finish(實際花的週期)（Step 42）。
    const std::vector<BusPhase>& phases() const;
    void finish(uint64_t cycles);
    // 一次走完 cycles_to_event() 個週期，和連續呼叫那麼多次 tick() 相同。
    void run_to_event();

  private:
    // 一層從啟動到完成要做的事：第 remaining 個週期走完時寫出結果、更新狀態。
    struct Job {
        uint64_t remaining = 0;   // 還要走幾個週期
        uint32_t cycles = 0;      // 完成時寫進 CYCLES 的值
        uint32_t err = 0;         // 0 = 成功；否則完成時的錯誤碼
        bool write_out = false;   // 完成時寫輸出、OUT_*（成功或溢位）
        uint32_t out_addr = 0;
        Shape out_shape{};
        std::vector<int8_t> out;  // 要寫回 RAM 的輸出（Mode::Rtl 是空的：RTL 自己寫）
        std::vector<BusPhase> phases;
        bool engine = false;      // 由 engine 走：做完的那個週期由它說，remaining 改成數走了幾個週期
    };

    uint32_t& reg(uint32_t offset);
    void reset();
    void start();
    // 規格 7.2 的檢查與計算；回傳這一層的 Job。
    Job prepare();
    bool in_ram(uint64_t addr, uint64_t n) const;     // 規格 7.2 的「在 RAM 裡」
    bool in_window(uint64_t addr, uint64_t n) const;  // 規格 7.5
    DmaWindow window() const;
    // 讀 n 個位元組；有任何一個讀不到（沒有裝置、裝置拒收）回傳 false。
    bool dma_read(uint32_t addr, uint32_t n, std::vector<unsigned char>& out);

    Bus& dma_;
    uint32_t ram_base_, ram_size_;
    NpuConfig cfg_;
    Mode mode_;
    LayerEngine* engine_;
    std::vector<uint32_t> regs_;  // 每 4 位元組一個，照暫存器表的位址
    std::optional<Job> job_;
};

}  // namespace bitexact::npu
