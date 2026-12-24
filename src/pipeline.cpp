#include "bitexact/pipeline.h"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <utility>

#include "bitexact/decode.h"

namespace bitexact {

namespace {

constexpr size_t kIF = 0, kID = 1, kEX = 2, kMEM = 3, kWB = 4;

// 排空的指令（規格第 3 節）：會改變後面指令的意思。
bool is_drain(Op op) {
    switch (op) {
        case Op::CSRRW: case Op::CSRRS: case Op::CSRRC:
        case Op::CSRRWI: case Op::CSRRSI: case Op::CSRRCI:
        case Op::MRET: case Op::WFI: case Op::FENCE_I:
            return true;
        default: return false;
    }
}

bool is_load(Op op) {
    return op == Op::LB || op == Op::LH || op == Op::LW || op == Op::LBU || op == Op::LHU;
}
bool is_mul(Op op) { return op == Op::MUL || op == Op::MULH || op == Op::MULHSU || op == Op::MULHU; }
bool is_div(Op op) { return op == Op::DIV || op == Op::DIVU || op == Op::REM || op == Op::REMU; }

}  // namespace

PipelineModel::PipelineModel(const PipelineConfig& config, Observer observer)
    : config_(config), predictor_(make_predictor(config.predictor)), observer_(std::move(observer)) {
    if (config.mul == 0 || config.div == 0) throw std::invalid_argument("PipelineModel：乘除法至少佔 EX 1 個週期");
}

PipelineSlot slot_of(uint32_t pc, const StepResult& step, const Commit& commit) {
    if (step.trapped) return {pc, 0, true};
    return {pc, commit.insn, false};
}

void PipelineModel::push(const PipelineSlot& slot) {
    if (finished_) throw std::logic_error("PipelineModel::push：已經 finish() 了");
    if (held_) fetch(*held_, slot.pc);
    held_ = slot;
}

void PipelineModel::finish() {
    if (finished_) return;
    finished_ = true;
    if (held_) fetch(*held_, held_->pc + 4);
    held_.reset();
    while (!empty()) clock(std::nullopt);
}

bool PipelineModel::empty() const {
    return std::none_of(now_.begin(), now_.end(), [](const Cell& c) { return c.item.has_value(); });
}

// 等到 IF 空出來，把這一條放進去。after：它的下一條真的在哪裡。
void PipelineModel::fetch(const PipelineSlot& slot, uint32_t after) {
    Item item;
    item.rec.slot = slot;
    if (slot.trap) {
        item.drain = true;
    } else {
        const Decoded d = decode(slot.insn);
        item.op = d.op;
        item.after = after;
        item.drain = is_drain(d.op);
        item.load = is_load(d.op);
        item.left = is_mul(d.op) ? config_.mul : is_div(d.op) ? config_.div : 1;
        item.rd = d.rd;  // 沒有用到的欄位是 0，正好等於「不相依」
        item.rs1 = d.rs1;
        item.rs2 = d.rs2;
    }
    while (!can_fetch()) {
        // 管線空了還不能抓：關上 IF 的那一條已經走了，沒有人會再打開。與其永遠轉下去，不如說出來。
        if (empty()) throw std::logic_error("PipelineModel：IF 關著，但是管線裡已經沒有指令（模型的錯）");
        clock(std::nullopt);
    }
    // 現在查表：看得到這個週期以前（含）在 EX 更新的。
    open_when_ = item.drain ? kWB : is_jump(item.op) ? predict(slot, after) : 0;
    item.serial = ++last_;
    clock(std::move(item));
}

// 猜一次。回傳 IF 從哪一級的下一個週期起才抓得到對的（0 = 一路都對）。
size_t PipelineModel::predict(const PipelineSlot& slot, uint32_t after) {
    const Guess g = predictor_->guess(slot.pc, decode(slot.insn));
    ++stats_.jumps;
    if (after != g.at_id) {
        ++stats_.wrong;
        return kEX;  // 在 EX 才知道猜錯
    }
    if (g.at_if == g.at_id) return 0;
    ++stats_.late;
    return kID;  // 方向猜對，但是到 ID 才算得出目標
}

// 下一個週期 IF 能不能放新的一條。
bool PipelineModel::can_fetch() const {
    // 關著的時候，要等關上它的那一條（就是最後抓的那一條）走到說好的那一級；下一個週期才從新的位址抓。
    // 認編號，不認種類：同一級裡可能是更早的另一條跳躍。
    if (open_when_) return now_[open_when_].item && now_[open_when_].item->serial == last_;
    return !now_[kID].item || can_issue(*now_[kID].item);
}

// 在 EX 的這一條，下一個週期還要留在 EX。
bool PipelineModel::ex_busy() const { return now_[kEX].item && now_[kEX].item->left > 1; }

// 這個週期在 ID 的這一條，下一個週期能不能進 EX。
// 前面的在 WB 沒關係：前半個週期寫、後半個週期讀。所以只看 EX 與 MEM。
// 有 forwarding 時只剩一種要等：要的值是載入，而載入還在 EX（下一個週期才讀記憶體）。
bool PipelineModel::can_issue(const Item& i) const {
    if (ex_busy()) return false;
    for (size_t s : {kEX, kMEM}) {
        const std::optional<Item>& older = now_[s].item;
        if (!older) continue;
        if (i.drain) return false;
        const bool late = !config_.forwarding || (s == kEX && older->load);
        if (late && older->rd != 0 && (older->rd == i.rs1 || older->rd == i.rs2)) return false;
    }
    return true;
}

// 走一個週期。第一步只讀 now_、寫 next；第二步一起換上。
void PipelineModel::clock(std::optional<Item> incoming) {
    ++cycle_;
    std::array<Cell, kStages> next{};
    next[kWB] = now_[kMEM];
    const Cell& id = now_[kID];
    if (ex_busy()) {
        // 乘除法還沒做完：前三格都不動，MEM 收到一個空格。
        next[kEX] = now_[kEX];
        --next[kEX].item->left;
        next[kID] = id;
        next[kIF] = incoming ? Cell{std::move(incoming), {}} : now_[kIF];
    } else if (!id.item || can_issue(*id.item)) {
        next[kMEM] = now_[kEX];
        next[kEX] = id;
        next[kID] = now_[kIF];
        next[kIF] = incoming ? Cell{std::move(incoming), {}} : Cell{std::nullopt, open_when_ == kWB ? Stall::Drain : Stall::Control};
    } else {
        // 停：ID、IF 留在原地，EX 收到一個空格，右邊照走。
        next[kMEM] = now_[kEX];
        next[kEX] = {std::nullopt, id.item->drain ? Stall::Drain : Stall::Data};
        next[kID] = id;
        next[kIF] = incoming ? Cell{std::move(incoming), {}} : now_[kIF];  // IF 空著時，停的時候也抓得進來
    }

    for (size_t s = 0; s < kStages; ++s)
        if (next[s].item && next[s].item->rec.at[s] == 0) next[s].item->rec.at[s] = cycle_;
    if (!ex_busy()) count(next[kEX]);
    if (const std::optional<Item>& done = next[kWB].item) {
        stats_.cycles = cycle_;
        if (!done->rec.slot.trap) ++stats_.retired;
        if (observer_) observer_(done->rec);
    }
    now_ = std::move(next);
    // 在 EX 知道答案，更新預測的表：這個週期之後才進 IF 的看得到。
    if (const std::optional<Item>& ex = now_[kEX].item; ex && is_jump(ex->op))
        predictor_->update(ex->rec.slot.pc, decode(ex->rec.slot.insn), ex->after);
}

// 每個週期看 EX 收到什麼。空格先記著，等到下一條真的進來才算：最後一條後面的空格不是停頓。
void PipelineModel::count(const Cell& ex) {
    if (!ex.item) {
        ++bubbles_[static_cast<size_t>(ex.why)];
        return;
    }
    if (started_)
        for (size_t k = 0; k < kStalls; ++k) stats_.stalls[k] += bubbles_[k];
    started_ = true;  // 第一條之前的 2 個空格算在「+ 4」裡
    bubbles_ = {};
    stats_.stalls[static_cast<size_t>(Stall::Multi)] += ex.item->left - 1;
    if (ex.item->rec.slot.trap) ++stats_.stalls[static_cast<size_t>(Stall::Drain)];  // 走完但不退休
}

std::string format_pipeline(const PipelineStats& s) {
    char buf[400];
    std::snprintf(buf, sizeof buf, "PIPELINE 週期 %llu = 退休 %llu + 4 + 資料 %llu + 控制 %llu + 排空 %llu + 多週期 %llu，CPI %.3f\n"
                  "PREDICT  跳躍 %llu：猜錯 %llu、方向對但目標晚一級 %llu",
                  static_cast<unsigned long long>(s.cycles), static_cast<unsigned long long>(s.retired),
                  static_cast<unsigned long long>(s.stall(Stall::Data)),
                  static_cast<unsigned long long>(s.stall(Stall::Control)),
                  static_cast<unsigned long long>(s.stall(Stall::Drain)),
                  static_cast<unsigned long long>(s.stall(Stall::Multi)), s.cpi(),
                  static_cast<unsigned long long>(s.jumps), static_cast<unsigned long long>(s.wrong),
                  static_cast<unsigned long long>(s.late));
    return buf;
}

std::string pipeline_view(const std::vector<PipelineModel::Record>& records) {
    if (records.empty()) return "";
    static constexpr const char* kNames[kStages] = {"IF", "ID", "EX", "MEM", "WB"};
    const uint64_t first = records.front().at[kIF], last = records.back().at[kWB];
    const size_t width = std::max<size_t>(5, std::to_string(last).size() + 2);
    const auto cell = [&](std::string s) { return s.append(width - std::min(width, s.size()), ' '); };
    const auto line = [](std::string s) { return s.substr(0, s.find_last_not_of(' ') + 1) + "\n"; };

    std::string text(21, ' ');
    for (uint64_t c = first; c <= last; ++c) text += cell(std::to_string(c));
    std::string out = line(text);
    for (const PipelineModel::Record& r : records) {
        char name[32];
        const std::string op(r.slot.trap ? "trap" : op_name(decode(r.slot.insn).op));
        std::snprintf(name, sizeof name, "%08x  %-11s", r.slot.pc, op.c_str());
        text = name;
        for (uint64_t c = first; c <= r.at[kWB]; ++c) {
            size_t s = kStages;  // 最後一個「已經進去了」的級
            while (s > 0 && r.at[s - 1] > c) --s;
            text += cell(s ? kNames[s - 1] : "");
        }
        out += line(text);
    }
    return out;
}

}  // namespace bitexact
