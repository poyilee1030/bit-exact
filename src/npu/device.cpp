#include "bitexact/npu/device.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <stdexcept>

#include "bitexact/npu/conv.h"
#include "bitexact/npu/layers.h"
#include "bitexact/npu/model.h"
#include "bitexact/npu/regs.h"
#include "bitexact/npu/tiling.h"

namespace bitexact::npu {

namespace {

struct Access {
    uint32_t offset, reset, rw, w1c, w1p;
};
#define BX_NPU_REG(name, off, reset, rw, w1c, w1p) Access{off, reset, rw, w1c, w1p},
constexpr Access kTable[] = {NPU_REGISTER_LIST(BX_NPU_REG)};
#undef BX_NPU_REG
constexpr uint32_t kRegCount = kTable[std::size(kTable) - 1].offset / 4 + 1;  // 表照位址排：最後一個就是最大的

const Access* find(uint32_t offset) {
    for (const Access& a : kTable)
        if (a.offset == offset) return &a;
    return nullptr;  // 沒有列出的位址
}

uint32_t clamp8(uint64_t v) { return static_cast<uint32_t>(std::min<uint64_t>(v, 255)); }

uint32_t le32(const std::vector<unsigned char>& b, size_t at) {
    return uint32_t{b[at]} | uint32_t{b[at + 1]} << 8 | uint32_t{b[at + 2]} << 16 | uint32_t{b[at + 3]} << 24;
}

// 功能模型：Phase 3 的各層函式（數值的標準答案）。
Tensor<int8_t> run_functional(const Layer& L, const Tensor<int8_t>& in) {
    switch (L.type) {
        case LayerType::Conv2d: return conv2d(in, L.weights, L.bias, L.conv);
        case LayerType::Depthwise: return depthwise_conv2d(in, L.weights, L.bias, L.conv);
        case LayerType::MaxPool: return max_pool(in, L.pool);
        case LayerType::AvgPool: return avg_pool(in, L.pool);
        case LayerType::Relu: return relu(in, L.relu_zero_point);
        case LayerType::FullyConnected: return fully_connected(in, L.weights, L.bias, L.conv);
    }
    throw std::logic_error("run_functional：不認得的層");
}

}  // namespace

NpuDevice::NpuDevice(Bus& dma, uint32_t ram_base, uint32_t ram_size, const NpuConfig& cfg, Mode mode,
                     LayerEngine* engine)
    : dma_(dma), ram_base_(ram_base), ram_size_(ram_size), cfg_(cfg), mode_(mode), engine_(engine), regs_(kRegCount, 0) {
    if (mode == Mode::Rtl && !engine) throw std::invalid_argument("NpuDevice：Mode::Rtl 要給 engine");
    if (mode == Mode::Rtl) engine->check(cfg);  // CONFIG 回報的硬體要和真的那一塊相同
    reset();
}

uint32_t NpuDevice::size() const { return NPU_SIZE; }

uint32_t& NpuDevice::reg(uint32_t offset) { return regs_.at(offset / 4); }

void NpuDevice::reset() {
    for (const Access& a : kTable) reg(a.offset) = a.reset;
    // 規格第 2 節：CONFIG 與 ACC_ROWS 回報建立時的硬體（緩衝區以 KiB 為單位、無條件捨去，超過 255 夾住）。
    reg(NPU_CONFIG_OFFSET) = clamp8(static_cast<uint64_t>(cfg_.n)) << NPU_CONFIG_ARRAY_N_SHIFT |
                             clamp8(cfg_.ibuf / 1024) << NPU_CONFIG_IBUF_KIB_SHIFT |
                             clamp8(cfg_.wbuf / 1024) << NPU_CONFIG_WBUF_KIB_SHIFT |
                             clamp8(cfg_.obuf / 1024) << NPU_CONFIG_OBUF_KIB_SHIFT;
    reg(NPU_ACC_ROWS_OFFSET) = static_cast<uint32_t>(cfg_.acc_rows) & NPU_ACC_ROWS_ROWS_MASK;
    if (job_ && job_->engine) engine_->reset();
    job_.reset();  // 正在算的層中止
}

MemResult NpuDevice::read(uint32_t offset, unsigned size, uint32_t& value) {
    if (size != 4 || offset % 4 != 0) return MemResult::AccessFault;
    value = find(offset) ? reg(offset) : 0;
    return MemResult::Ok;
}

MemResult NpuDevice::write(uint32_t offset, unsigned size, uint32_t value) {
    if (size != 4 || offset % 4 != 0) return MemResult::AccessFault;
    const Access* a = find(offset);
    if (!a) return MemResult::Ok;  // 沒有列出的位址：寫入沒有作用
    const bool busy = reg(NPU_STATUS_OFFSET) & NPU_STATUS_BUSY_MASK;
    if (offset == NPU_CTRL_OFFSET) {
        if (value & NPU_CTRL_SOFT_RESET_MASK) {  // 同一次寫入也有 START：只做 SOFT_RESET（規格 7.1）
            reset();
            return MemResult::Ok;
        }
        reg(offset) = (reg(offset) & ~a->rw) | (value & a->rw);
        if (value & NPU_CTRL_START_MASK) {
            if (busy) {  // BUSY 時又寫 START：當下設 ERROR；正在算的層不受影響
                reg(NPU_STATUS_OFFSET) |= NPU_STATUS_ERROR_MASK;
                reg(NPU_ERR_CODE_OFFSET) = NPU_ERR_BUSY;
            } else {
                start();
            }
        }
        return MemResult::Ok;
    }
    // BUSY 期間寫設定暫存器（0x020–0x03C、0x050–0x054）沒有作用。
    if (busy && ((offset >= NPU_LAYER_ADDR_OFFSET && offset <= NPU_IN_ZP_OFFSET) || offset >= NPU_DMA_BASE_OFFSET))
        return MemResult::Ok;
    uint32_t& r = reg(offset);
    r = (r & ~a->rw) | (value & a->rw);  // rw：只換欄位內的位元
    r &= ~(value & a->w1c);              // w1c：寫 1 清除
    return MemResult::Ok;
}

bool NpuDevice::irq() const {
    const uint32_t ctrl = regs_.at(NPU_CTRL_OFFSET / 4);
    const uint32_t status = regs_.at(NPU_STATUS_OFFSET / 4);
    return (ctrl & NPU_CTRL_IRQ_EN_MASK) && (status & (NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK));
}

void NpuDevice::tick() {
    if (!job_) return;
    if (job_->engine) {
        // RTL 真的走一個時脈；搬運的那個週期，它的 DMA 經同一條匯流排讀寫 RAM。
        const bool done = engine_->tick([this](uint32_t addr, bool write, uint8_t& v) {
            uint32_t word = v;
            const MemResult r = write ? dma_.write(addr, 1, word) : dma_.read(addr, 1, word);
            v = static_cast<uint8_t>(word);
            return r == MemResult::Ok;
        });
        ++job_->remaining;
        if (!done) return;
        job_->cycles = static_cast<uint32_t>(std::min<uint64_t>(job_->remaining, std::numeric_limits<uint32_t>::max()));
        if (engine_->refused()) {  // 電路自己擋下的（規格 7.5）：什麼都沒搬，OUT_* 也不動
            job_->err = NPU_ERR_ADDR;
            job_->write_out = false;
        } else if (engine_->memory_fault()) job_->err = NPU_ERR_ADDR;  // 啟動時試讀過，不該發生
        else if (engine_->overflow()) job_->err = NPU_ERR_OVERFLOW;
    } else if (--job_->remaining > 0) {
        return;
    }
    // 第 T 個週期走完：寫出輸出（DMA 在完成的那一刻一次寫完，規格第 10 節），更新暫存器。
    Job& j = *job_;
    if (j.write_out) {
        for (size_t i = 0; i < j.out.size(); ++i)
            if (dma_.write(j.out_addr + static_cast<uint32_t>(i), 1, static_cast<uint8_t>(j.out[i])) != MemResult::Ok &&
                j.err == NPU_ERR_NONE)
                j.err = NPU_ERR_ADDR;  // 啟動時試讀過，不該發生；真的發生就報出來，不默默丟掉
        reg(NPU_OUT_H_OFFSET) = static_cast<uint32_t>(j.out_shape.h);
        reg(NPU_OUT_W_OFFSET) = static_cast<uint32_t>(j.out_shape.w);
        reg(NPU_OUT_C_OFFSET) = static_cast<uint32_t>(j.out_shape.c);
    }
    reg(NPU_CYCLES_OFFSET) = j.cycles;
    uint32_t& st = reg(NPU_STATUS_OFFSET);
    st &= ~NPU_STATUS_BUSY_MASK;
    if (j.err == NPU_ERR_NONE) {
        st |= NPU_STATUS_DONE_MASK;
    } else {
        st |= NPU_STATUS_ERROR_MASK;
        reg(NPU_ERR_CODE_OFFSET) = j.err;
    }
    job_.reset();
}

const std::vector<BusPhase>& NpuDevice::phases() const {
    static const std::vector<BusPhase> kNone;
    return job_ ? job_->phases : kNone;
}

void NpuDevice::finish(uint64_t cycles) {
    if (!job_ || job_->engine) return;
    job_->cycles = static_cast<uint32_t>(std::min<uint64_t>(cycles, std::numeric_limits<uint32_t>::max()));
    run_to_event();
}

void NpuDevice::run_to_event() {
    if (!job_) return;
    if (!job_->engine) job_->remaining = 1;
    tick();
}

void NpuDevice::start() {
    uint32_t& st = reg(NPU_STATUS_OFFSET);
    st &= ~(NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK);  // 規格 7.1：先清 DONE、ERROR（ERR_CODE 不清）
    st |= NPU_STATUS_BUSY_MASK;
    job_ = prepare();
}

bool NpuDevice::in_ram(uint64_t addr, uint64_t n) const {
    return addr >= ram_base_ && addr + n <= uint64_t{ram_base_} + ram_size_;
}

bool NpuDevice::in_window(uint64_t addr, uint64_t n) const {
    const DmaWindow w = window();
    return addr >= w.base && addr + n <= uint64_t{w.limit} + 1;  // limit 含在內（規格 7.5）
}

DmaWindow NpuDevice::window() const { return {regs_[NPU_DMA_BASE_OFFSET / 4], regs_[NPU_DMA_LIMIT_OFFSET / 4]}; }

bool NpuDevice::dma_read(uint32_t addr, uint32_t n, std::vector<unsigned char>& out) {
    out.assign(n, 0);
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t v = 0;
        if (dma_.read(addr + i, 1, v) != MemResult::Ok) return false;  // 範圍裡有讀不到的位元組
        out[i] = static_cast<unsigned char>(v);
    }
    return true;
}

NpuDevice::Job NpuDevice::prepare() {
    // 啟動時的檢查出錯：C_START 個週期之後報錯，CYCLES = C_START，不讀寫張量（規格 7.2）。
    auto fail = [](uint32_t code) {
        Job j;
        j.remaining = kNpuStartCycles;
        j.cycles = static_cast<uint32_t>(kNpuStartCycles);
        j.err = code;
        return j;
    };
    const uint32_t la = reg(NPU_LAYER_ADDR_OFFSET);
    // 1. 層紀錄對齊 4 位元組、標頭（8 位元組）碰得到。
    std::vector<unsigned char> hdr, body, raw, probe;
    if (la % 4 != 0 || !in_ram(la, 8) || !in_window(la, 8) || !dma_read(la, 8, hdr)) return fail(NPU_ERR_ADDR);
    const uint32_t type = le32(hdr, 0), b = le32(hdr, 4);
    // 2. 種類。
    if (type < 1 || type > 6) return fail(NPU_ERR_LAYER_TYPE);
    // 3. 整筆紀錄碰得到；B 和依內容算出的大小相同。
    //    RTL 模式也在這裡查：標頭與內容是這段 C++ 讀的（解析層紀錄不在電路裡，決策 D82），誰去讀，誰就要先查。
    if (!in_ram(uint64_t{la} + 8, b) || !in_window(uint64_t{la} + 8, b) || !dma_read(la + 8, b, body)) return fail(NPU_ERR_ADDR);
    const int h = static_cast<int>(reg(NPU_IN_H_OFFSET)), w = static_cast<int>(reg(NPU_IN_W_OFFSET)),
              c = static_cast<int>(reg(NPU_IN_C_OFFSET));
    const auto zp = static_cast<int32_t>(static_cast<int8_t>(reg(NPU_IN_ZP_OFFSET) & 0xFFu));  // int8 的二補數
    const bool dims_ok = h >= 1 && h <= 1024 && w >= 1 && w <= 1024 && c >= 1 && c <= 1024;
    const Shape in_shape{1, dims_ok ? h : 1, dims_ok ? w : 1, dims_ok ? c : 1};
    Layer L;
    const RecordCheck rc = parse_layer_record(type, body, 0, body.size(), in_shape, zp, &L, false);
    if (rc.error == RecordError::Size) return fail(NPU_ERR_LAYER_SIZE);
    // 4. 形狀與參數（和功能模型同一組檢查）。
    if (!dims_ok || rc.error == RecordError::Shape) return fail(NPU_ERR_SHAPE);
    // 5. 上限：功能模型的上限，以及切到最小的塊仍放不進緩衝區（規格第 8 節）。
    if (rc.error == RecordError::TooLarge) return fail(NPU_ERR_TOO_LARGE);
    try {
        const Tensor<int8_t> shape_only(in_shape);
        check_fits(L, shape_only, cfg_);
        // RTL 不切塊：架構模型會切開來算的層，它拒收（兩種模式唯一允許的行為差別，規格第 8 節）。
        if (mode_ == Mode::Rtl && plan_tiles(layer_geometry(L, shape_only), cfg_).tiles.size() != 1) return fail(NPU_ERR_TOO_LARGE);
    } catch (const NpuError& e) {
        return fail(e.code);
    }
    // 6. 輸入與輸出的範圍都在 RAM 與視窗裡，而且每一個位元組都存取得到（規格第 10 節）：
    //    輸入在這一刻讀進來（DMA 啟動時讀）；輸出區先試讀一次，完成時才寫。
    const uint32_t ia = reg(NPU_IN_ADDR_OFFSET), oa = reg(NPU_OUT_ADDR_OFFSET);
    const Shape os = L.output_shape;
    const auto in_n = static_cast<uint32_t>(in_shape.elements()), out_n = static_cast<uint32_t>(os.elements());
    if (!in_ram(ia, in_n) || !in_ram(oa, out_n)) return fail(NPU_ERR_ADDR);
    const bool visible = in_window(ia, in_n) && in_window(oa, out_n);
    // RTL 模式：視窗由電路自己擋（rtl/npu_core.sv），這裡不攔；只是不去試讀視窗外的位元組。
    if (!visible && mode_ != Mode::Rtl) return fail(NPU_ERR_ADDR);
    if (visible && (!dma_read(ia, in_n, raw) || !dma_read(oa, out_n, probe))) return fail(NPU_ERR_ADDR);
    Tensor<int8_t> input(in_shape);
    for (size_t i = 0; i < raw.size(); ++i) input.data()[i] = static_cast<int8_t>(raw[i]);

    Job j;
    j.write_out = true;
    j.out_addr = oa;
    j.out_shape = os;
    if (mode_ == Mode::Rtl) {
        engine_->start(layer_config(L, layer_geometry(L, input)), la, ia, oa, window());
        j.engine = true;
        return j;
    }
    // 時間只看形狀（規格第 9 節）：用填滿輸入 zero point 的輸入跑一次架構模型，累加器只有 bias，不會溢位。
    uint64_t total = 16;  // 功能模型模式：固定 16 個週期
    if (mode_ == Mode::Cycle) {
        Tensor<int8_t> flat(in_shape);
        std::fill(flat.data().begin(), flat.data().end(), static_cast<int8_t>(zp));
        LayerStats st;
        run_layer_cycle(L, flat, cfg_, &st);
        total = st.total_cycles;
        j.phases = std::move(st.phases);
    }
    j.remaining = total;
    j.cycles = static_cast<uint32_t>(std::min<uint64_t>(total, std::numeric_limits<uint32_t>::max()));
    try {
        const Tensor<int8_t> out = mode_ == Mode::Cycle ? run_layer_cycle(L, input, cfg_) : run_functional(L, input);
        j.out = out.data();
    } catch (const std::overflow_error&) {
        // 溢位：照常走完總週期才報錯；OUT_* 照常寫好，輸出區的內容不保證（這裡不寫）。
        j.err = NPU_ERR_OVERFLOW;
        j.out.clear();
    }
    return j;
}

}  // namespace bitexact::npu
