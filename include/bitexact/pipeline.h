// 五級管線的週期模型（docs/cpu-timing-spec.md）：只看指令流，不碰暫存器與記憶體的值。
//
// Hart 一步做完一條指令；這個模型把同一串指令再走一次管線，算出每一條在哪個週期進哪一級。
// 每個週期分兩步（和 NPU 的架構模型 mac_array.h 一樣）：先用這個週期的五格算出下一個週期的五格，再一起換上。
//
//   PipelineModel p;
//   for (每一步) p.push(slot_of(pc, step, commit));
//   p.finish();
//   p.stats().cycles
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "bitexact/branch_predictor.h"
#include "bitexact/hart.h"

namespace bitexact {

// 走管線的一條：退休的指令，或發生例外的指令、進中斷（trap = true，照「排空」走完，不退休）。
struct PipelineSlot {
    uint32_t pc = 0;
    uint32_t insn = 0;  // trap 時沒有意義
    bool trap = false;
};
// Hart::step() 的結果 → 一條。pc 是這一步開始前的 PC。
PipelineSlot slot_of(uint32_t pc, const StepResult& step, const Commit& commit);

enum class Stage : uint8_t { IF, ID, EX, MEM, WB };
inline constexpr size_t kStages = 5;

// 停頓的原因（規格第 5 節）。
enum class Stall : uint8_t { Data, Control, Drain, Multi };
inline constexpr size_t kStalls = 4;

// 規格第 6 節的參數。
struct PipelineConfig {
    bool forwarding = true;
    unsigned mul = 3;   // 乘法佔住 EX 幾個週期
    unsigned div = 34;  // 除法與餘數
    PredictorKind predictor = PredictorKind::None;
};

struct PipelineStats {
    uint64_t cycles = 0;
    uint64_t retired = 0;
    std::array<uint64_t, kStalls> stalls{};  // 用 Stall 當索引；cycles = retired + 4 + 全部加起來
    // 分支預測（規格 4.6）：跳躍幾條、猜錯幾次（作廢 2 條）、方向猜對但到 ID 才知道目標幾次（最多作廢 1 條）。
    uint64_t jumps = 0, wrong = 0, late = 0;
    uint64_t stall(Stall s) const { return stalls[static_cast<size_t>(s)]; }
    double cpi() const { return retired ? static_cast<double>(cycles) / static_cast<double>(retired) : 0.0; }
};

class PipelineModel {
  public:
    // 一條走完之後：它第一次進到每一級的週期（從 1 開始）。
    struct Record {
        PipelineSlot slot;
        std::array<uint64_t, kStages> at{};
    };
    using Observer = std::function<void(const Record&)>;

    // mul、div 要至少 1，否則丟 std::invalid_argument。
    explicit PipelineModel(const PipelineConfig& config = {}, Observer observer = nullptr);

    // 下一條要進管線的。跳躍要看「下一條是不是 PC + 4」才知道跳了沒有，所以模型晚一條才真的抓。
    void push(const PipelineSlot& slot);
    // 沒有下一條了：走到最後一條寫回。之後不能再 push。
    void finish();
    const PipelineStats& stats() const { return stats_; }

  private:
    // 一級裡的一條；沒有值就是空格（bubble），why 是這一格為什麼空。
    struct Item {
        Record rec;
        uint8_t rd = 0, rs1 = 0, rs2 = 0;  // 0 = 沒有（x0 也不算相依）
        bool load = false;   // 值要到 MEM 結束才有
        unsigned left = 1;   // 還要佔住 EX 幾個週期（含這一個）
        bool drain = false;  // 排空的指令
        Op op = Op::ILLEGAL;
        uint32_t after = 0;    // 真的下一條在哪裡
        uint64_t serial = 0;  // 第幾條抓的
    };
    struct Cell {
        std::optional<Item> item;
        Stall why = Stall::Control;
    };

    void fetch(const PipelineSlot& slot, uint32_t after);
    size_t predict(const PipelineSlot& slot, uint32_t after);
    void clock(std::optional<Item> incoming);
    bool ex_busy() const;
    bool can_issue(const Item& i) const;
    bool can_fetch() const;
    bool empty() const;
    void count(const Cell& ex);

    PipelineConfig config_;
    std::unique_ptr<BranchPredictor> predictor_;
    std::array<Cell, kStages> now_{};  // 這個週期的五格
    std::optional<PipelineSlot> held_;  // 還不知道下一條是誰，先不抓
    size_t open_when_ = 0;              // IF 關著：等最後抓的那一條走到這一級（0 = 開著）
    uint64_t last_ = 0;                 // 最後抓的是第幾條
    bool started_ = false;              // EX 進過第一條了：在那之前的空格不是停頓
    bool finished_ = false;
    uint64_t cycle_ = 0;
    std::array<uint64_t, kStalls> bubbles_{};  // 上一條進 EX 之後收到的空格
    Observer observer_;
    PipelineStats stats_;
};

// bitexact run --cpu-model=pipeline 印的兩行（不含最後的換行）；scripts/golden/pipeline.py 印同樣的格式。
std::string format_pipeline(const PipelineStats& s);

// 管線圖：一列一條、一欄一個週期，停著的時候重複那一級的名字（和規格第 7 節相同）。
std::string pipeline_view(const std::vector<PipelineModel::Record>& records);

}  // namespace bitexact
