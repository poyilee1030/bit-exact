// NPU 的 DMA（Step 16）：外部記憶體是固定頻寬，每次搬運 16 + ceil(n / 8) 週期（docs/npu-spec.md 第 9 節）。
// 不模擬 DRAM 的列、bank，也不模擬匯流排仲裁；這裡只記帳：搬了幾次、幾拍、各種資料幾個位元組。
#pragma once

#include <cstdint>

namespace bitexact::npu {

enum class DmaKind { Record = 0, Input = 1, Output = 2 };  // 層紀錄（參數與權重）、輸入、輸出

struct DmaStats {
    uint64_t transfers = 0;   // 搬運的次數：每次固定 16 週期（報告裡的「等待」）
    uint64_t beats = 0;       // 每次 ceil(n / 8) 的總和：真的在搬資料的週期（報告裡的「搬運」）
    uint64_t bytes[3] = {};   // 依 DmaKind
    uint64_t cycles() const { return 16 * transfers + beats; }
    uint64_t total_bytes() const { return bytes[0] + bytes[1] + bytes[2]; }
};

class Dma {
  public:
    // 搬 n 個位元組，回傳這次用的週期數。
    uint64_t move(DmaKind kind, uint64_t n);
    const DmaStats& stats() const { return stats_; }

  private:
    DmaStats stats_;
};

}  // namespace bitexact::npu
