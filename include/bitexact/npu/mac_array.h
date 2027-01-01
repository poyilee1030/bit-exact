// NPU 的架構模型（Step 15）：照 docs/npu-spec.md 一個週期一個週期地走。
//
// 數值的標準答案是功能模型（conv.h、layers.h）：這裡每一層的輸出都要和它逐位元相同。
// 週期數的標準答案是規格第 4、5、9 節的公式：這裡是「照時序數出來」的，不是套公式。
#pragma once

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/layers.h"
#include "bitexact/npu/model.h"
#include "bitexact/npu/tensor.h"

namespace bitexact::npu {

// 規格第 2 節的硬體參數。測試可以用別的 N 與緩衝區大小建立。
struct NpuConfig {
    int n = 8;               // MAC 陣列 N×N
    size_t ibuf = 8 * 1024;  // 輸入緩衝（位元組）
    size_t wbuf = 8 * 1024;  // 權重緩衝（權重與每通道 m、s、bias）
    size_t obuf = 8 * 1024;  // 輸出緩衝
    int acc_rows = 256;      // 累加器的列數（每列 N 個 int32）
};

inline constexpr uint64_t kNpuStartCycles = 4;                                        // 規格第 2 節的 C_START
inline constexpr int kReadStages = 2;     // 緩衝區與累加器是 SRAM：給了位址，第幾個週期才用得到值（規格第 2 節）
inline constexpr int kRequantStages = 4;  // 再量化管線有幾排正反器：累加值讀出來之後第幾個週期寫進 OBUF（規格 4.2）
inline constexpr uint64_t kDivCycles = 8;  // 平均池化的每個窗口多幾個週期做除法（規格第 5 節）
inline constexpr uint64_t dma_cycles(uint64_t bytes) { return 16 + (bytes + 7) / 8; }  // 規格第 9 節

// 陣列裡發生的一件事（測試用來檢查規格 4.1 的時序）。週期從這次矩陣乘法開始時算 0。
struct ArrayEvent {
    enum Kind { LoadRow, Mac, Output, Requant, Write } kind;
    uint64_t cycle;
    int row = -1;  // LoadRow：這一塊的第幾個載入週期（卷積、全連接載入的其實是第 row 行，規格 4.1）；Mac：PE 的列
    int col = -1;  // Mac：PE 的行；Output：第幾行
    int p = -1;    // Mac、Output、Requant（讀累加器、送進再量化）、Write（int8 寫出去）：第幾個輸入向量（輸出位置）
    int64_t psum = 0;  // Mac：這個 PE 這個週期算出來的部分和；Output：離開陣列的部分和（Step 22：和 RTL 逐週期比）
};

// N×N 的 weight-stationary 陣列（規格第 4 節）。
class MacArray {
  public:
    explicit MacArray(int n);
    int n() const { return n_; }

    // Y = X × W，X 是 P×K（已經減過 zero point、圖外是 0），W 是 K×M。acc 進來時是初值（bias），
    // 出去時加上了乘積（int64：超出 int32 由呼叫者判斷，規格 7.4）。回傳這次用的週期數（含每個輸出塊讀累加器、再量化的 P + 6 個週期；不含一開始等 SRAM 的 2 個週期）。
    uint64_t gemm(int P, int K, int M, const std::vector<int32_t>& X, const std::vector<int8_t>& W,
                  std::vector<int64_t>& acc, const std::function<void(const ArrayEvent&)>& trace = {}) const;

  private:
    int n_;
};

// 一層裡的一次搬運（Step 42）：先有 idle 個週期用不到匯流排（啟動、計算、每次搬運固定的 16 週期），再搬 bytes 個位元組。
// 規格第 9 節的總週期 = Σ (idle + ceil(bytes / 8))。
struct BusPhase {
    uint64_t idle = 0;
    uint64_t bytes = 0;
    bool write = false;
};

// 一層的統計（規格第 4.2、9 節）。
struct LayerStats {
    uint64_t compute_cycles = 0;  // 陣列或 PPU 的計算週期
    uint64_t total_cycles = 0;    // C_START + 讀紀錄 + 讀輸入 + 計算 + 寫輸出
    uint64_t useful_macs = 0;     // 有用的乘加次數（池化、ReLU 是 0）
    uint64_t ext_bytes = 0;       // 外部記憶體流量：所有 DMA 的位元組數
    // Step 16：總週期 = 計算 + 搬運 + 等待（規格第 9 節）。
    uint64_t transfer_cycles = 0;  // 每次 DMA 的 ceil(n / 8)：真的在搬資料
    uint64_t wait_cycles = 0;      // C_START + 每次 DMA 固定的 16 週期
    uint64_t tiles = 0;            // 切成幾塊（規格第 8 節；放得進時是 1）
    std::vector<BusPhase> phases;  // 依序的每一次搬運（一批時沒有）
};

// 每一層的架構模型（一批時一張一張啟動，統計加總）。參數的檢查和功能模型共用（形狀或參數不合規格丟 invalid_argument，
// 累加器超出 int32 丟 overflow_error）；緩衝區放不下時照規格第 8 節切塊，連最小的塊都放不下丟 NpuError。
// stats 不是 nullptr 時寫進這一層的統計（計算、搬運、等待、總週期、流量、塊數）。
Tensor<int8_t> cycle_conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter, const std::vector<int32_t>& bias,
                            const ConvParams& p, const NpuConfig& cfg, LayerStats* stats = nullptr,
                            Tensor<int32_t>* acc = nullptr);
Tensor<int8_t> cycle_depthwise_conv2d(const Tensor<int8_t>& input, const Tensor<int8_t>& filter,
                                      const std::vector<int32_t>& bias, const ConvParams& p, const NpuConfig& cfg,
                                      LayerStats* stats = nullptr, Tensor<int32_t>* acc = nullptr);
Tensor<int8_t> cycle_fully_connected(const Tensor<int8_t>& input, const Tensor<int8_t>& weights,
                                     const std::vector<int32_t>& bias, const ConvParams& p, const NpuConfig& cfg,
                                     LayerStats* stats = nullptr, Tensor<int32_t>* acc = nullptr);
Tensor<int8_t> cycle_max_pool(const Tensor<int8_t>& input, const PoolParams& p, const NpuConfig& cfg,
                              LayerStats* stats = nullptr);
Tensor<int8_t> cycle_avg_pool(const Tensor<int8_t>& input, const PoolParams& p, const NpuConfig& cfg,
                              LayerStats* stats = nullptr);
Tensor<int8_t> cycle_relu(const Tensor<int8_t>& input, int32_t zero_point, const NpuConfig& cfg,
                          LayerStats* stats = nullptr);

// NPU 拒收的層（規格 7.3 的錯誤碼）。
struct NpuError : std::runtime_error {
    uint32_t code;
    NpuError(uint32_t c, const std::string& what) : std::runtime_error(what), code(c) {}
};

// 一筆層紀錄的位元組數（8 + B，docs/model-format.md）。
uint64_t layer_record_bytes(const Layer& layer);

// 規格 7.2 的第 4、5 步：先用真正的輸入檢查形狀與參數（不合丟 std::invalid_argument，和功能模型同一句話），
// 再看切到最小的塊放不放得進緩衝區（規格第 8 節）；放不進丟 NpuError（NPU_ERR_TOO_LARGE）。
void check_fits(const Layer& layer, const Tensor<int8_t>& input, const NpuConfig& cfg);

// 一層照塊算（規格第 8 節）：數值、計算週期、DMA 的搬運與等待都算進 stats（總週期、流量）。
// NPU 一次只算 1 張；輸入是一批時一張一張啟動，統計加總。
Tensor<int8_t> run_layer_cycle(const Layer& layer, const Tensor<int8_t>& input, const NpuConfig& cfg,
                               LayerStats* stats = nullptr, Tensor<int32_t>* acc = nullptr);

// 用架構模型跑整個模型：每一層照塊算；stats 不是 nullptr 時每層一筆（含 DMA 與總週期）。
// 一次一張影像：NPU 的暫存器只有 IN_H／W／C，沒有批次（規格第 6 節），所以 N ≠ 1 丟 std::invalid_argument；
// 功能模型的 Model::run 可以一次跑一批，要比對時一張一張呼叫。
std::vector<LayerOutput> run_model_cycle(const Model& model, const Tensor<int8_t>& input, const NpuConfig& cfg,
                                         std::vector<LayerStats>* stats = nullptr);

}  // namespace bitexact::npu
