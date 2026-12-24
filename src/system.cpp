#include "bitexact/system.h"

#include <cstdio>
#include <string>

#include "bitexact/npu/regs.h"
#include "bitexact/trap.h"
#include "bitexact/trace.h"

namespace bitexact {

namespace {
std::string hex(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%08x", v);
    return buf;
}

// RAM 的一段視窗：把 [offset, offset + size) 這一段當成一個獨立的裝置掛上匯流排。
// tohost 在 RAM 中間，用兩個視窗把它前後的 RAM 接上去，中間留給 ToHost。
class RamView : public Device {
  public:
    RamView(Ram& ram, uint32_t offset, uint32_t size) : ram_(ram), offset_(offset), size_(size) {}
    uint32_t size() const override { return size_; }
    MemResult read(uint32_t off, unsigned size, uint32_t& value) override {
        return ram_.read(offset_ + off, size, value);
    }
    MemResult write(uint32_t off, unsigned size, uint32_t value) override {
        return ram_.write(offset_ + off, size, value);
    }

  private:
    Ram& ram_;
    uint32_t offset_, size_;
};
}  // namespace

LoadedImage load_image(const ElfImage& image, uint32_t ram_base, Ram& ram, ToHost& tohost) {
    const uint64_t ram_end = uint64_t{ram_base} + ram.size();
    // 先全部檢查完才寫 RAM：載入失敗時 RAM 保持原樣，不會留下半個程式。
    for (const ElfSegment& seg : image.segments)
        if (seg.addr < ram_base || uint64_t{seg.addr} + seg.memsz > ram_end)
            throw ElfError("段 " + hex(seg.addr) + "（" + std::to_string(seg.memsz) +
                           " 位元組）不在 RAM [" + hex(ram_base) + ", " +
                           hex(static_cast<uint32_t>(ram_end - 1)) + "] 裡");
    if (!image.tohost) throw ElfError("找不到 tohost 符號：程式沒辦法回報結果");
    const uint32_t t = *image.tohost;
    if (t < ram_base || uint64_t{t} + tohost.size() > ram_end || t % 8 != 0)
        throw ElfError("tohost 不在 RAM 裡，或沒有對齊 8 位元組");
    // 直接寫進 RAM 本體：tohost 那 8 個位元組也寫（是 0），但之後被 ToHost 裝置蓋住，看不到。
    for (const ElfSegment& seg : image.segments)
        ram.load(seg.addr - ram_base, seg.bytes);  // .bss：Ram 一開始就是 0，不用另外補

    const uint32_t lo = t - ram_base;
    const uint32_t hi = lo + tohost.size();
    LoadedImage out;
    out.tohost_base = t;
    if (lo > 0) out.low = std::make_unique<RamView>(ram, 0, lo);
    if (hi < ram.size()) out.high = std::make_unique<RamView>(ram, hi, ram.size() - hi);
    return out;
}

void RunLog::record(uint32_t pc, const StepResult& s, const Commit& commit, std::FILE* trace) {
    ++r_.steps;
    r_.ended_waiting = s.waiting;
    if (s.waiting) {
        ++r_.waiting;
    } else if (s.trapped && (s.cause & cause::kInterrupt)) {
        ++r_.interrupts;
    } else if (s.trapped) {
        if (!r_.first_trap) {
            r_.first_trap = s;
            r_.first_trap_pc = pc;
        }
        r_.last_trap = s;
        r_.last_trap_pc = pc;
    } else if (trace) {
        std::fprintf(trace, "%s\n", format_commit(commit).c_str());
    }
}

RunResult RunLog::finish(const ToHost& tohost) {
    r_.tohost_value = tohost.value();
    r_.test_number = tohost.test_number();
    switch (tohost.state()) {
        case ToHost::State::Passed: r_.outcome = RunResult::Outcome::Passed; break;
        case ToHost::State::Failed: r_.outcome = RunResult::Outcome::Failed; break;
        case ToHost::State::Unsupported: r_.outcome = RunResult::Outcome::Unsupported; break;
        case ToHost::State::Running: r_.outcome = RunResult::Outcome::Timeout; break;
    }
    return r_;
}

static_assert(System::kNpuBase == NPU_BASE_ADDR, "NPU 的位址要和暫存器表（spec/npu_regs.toml）一致");

System::System(uint32_t ram_size, std::FILE* console, npu::NpuDevice::Mode npu_mode,
               npu::LayerEngine* npu_engine)
    : ram_(ram_size), console_(console), npu_(bus_, kRamBase, ram_size, npu::NpuConfig{}, npu_mode, npu_engine), hart_(bus_) {
    bus_.map(kConsoleBase, console_);  // 和 Spike 的 UART 同一個位址（D20）
    bus_.map(kNpuBase, npu_);
    bus_.map(kClintBase, clint_);
    sample_devices();  // mtimecmp 從 0 開始，所以第一條指令就看得到 MTIP
}
System::~System() = default;

void System::load(const ElfImage& image) {
    if (loaded_) throw ElfError("System::load 只能呼叫一次");
    ram_parts_ = load_image(image, kRamBase, ram_, tohost_);
    if (ram_parts_.low) bus_.map(kRamBase, *ram_parts_.low);
    bus_.map(ram_parts_.tohost_base, tohost_);
    if (ram_parts_.high) bus_.map(ram_parts_.high_base(), *ram_parts_.high);
    hart_.set_pc(image.entry);
    loaded_ = true;
}

// 中斷線是位準：下一步開始時，核心看到的是這一步走完的狀態。
void System::sample_devices() {
    hart_.set_interrupts((npu_.irq() ? mip::kMeip : 0) | (clint_.software_irq() ? mip::kMsip : 0) |
                         (clint_.timer_irq() ? mip::kMtip : 0));
    hart_.csrs().set_time(clint_.mtime());
}

RunResult System::run(uint64_t max_steps, std::FILE* trace, PipelineModel* pipeline) {
    RunLog log;
    while (!tohost_.done() && log.steps() < max_steps) {
        const uint32_t pc = hart_.pc();
        const StepResult s = hart_.step();
        if (pipeline && !s.waiting) pipeline->push(slot_of(pc, s, hart_.last_commit()));
        npu_.tick();  // 這一步（退休一條指令或一次 trap）NPU 走一個週期：寫 START 的那一步就是第 1 個週期
        clint_.tick();  // 停在 wfi 的那一步也算：時間照走，才有人叫得醒它
        sample_devices();
        log.record(pc, s, hart_.last_commit(), trace);
    }
    if (pipeline) pipeline->finish();
    return log.finish(tohost_);
}

}  // namespace bitexact
