#include "bitexact/npu/rtl_engine.h"

#include <Vnpu_core.h>
#include <verilated.h>
#include <verilated_fst_c.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <system_error>

#include "bitexact/npu/regs.h"
#include "bitexact/npu/tiling.h"

namespace bitexact::npu {

namespace {

constexpr int kArrayN = 8;            // rtl/npu_pkg.sv 的 ARRAY_N、BUF_BYTES、ACC_ROWS：編譯時就定了，不能改
constexpr size_t kBufferBytes = 8192;
constexpr int kAccRows = 256;
constexpr int kStageCompute = 4;      // rtl/npu_core.sv 的 COMPUTE

// 有號數放進 bits 位元寬的接腳：Verilator 的接腳是無號整數，多的位元要是 0。
template <typename Pin>
void put(Pin& pin, int64_t v, unsigned bits) {
    pin = static_cast<Pin>(static_cast<uint64_t>(v) & ((uint64_t{1} << bits) - 1));
}

}  // namespace

struct RtlEngine::Impl {
    VerilatedContext ctx;
    std::unique_ptr<Vnpu_core> dut;
    std::unique_ptr<VerilatedFstC> wave;
    bool overflow = false, refused = false, fault = false;
    // 外部記憶體（規格第 9 節）：每次搬運先等 16 個週期。
    uint32_t left = 0;  // 這次搬運還剩幾個位元組；0 = 沒有在搬
    int wait = 0;
    // run_layer() 的統計與累加值。
    uint64_t cycles = 0, compute = 0, beats = 0, transfers = 0, bytes = 0;
    std::vector<int64_t> acc;

    Impl() {
        ctx.traceEverOn(true);
        dut = std::make_unique<Vnpu_core>(&ctx);
        dut->clk = 0;
        dut->start = 0;
        dut->mem_ack = 0;
        reset();
    }
    ~Impl() { dut->final(); }

    void edge() {
        dut->eval();
        if (wave) wave->dump(ctx.time());
        ctx.timeInc(5);
        dut->clk = 1;
        dut->eval();
        if (wave) wave->dump(ctx.time());
        ctx.timeInc(5);
        dut->clk = 0;
        dut->eval();
    }
    void reset() {
        dut->rst_n = 0;
        edge();
        dut->rst_n = 1;
        dut->mem_ack = 0;  // 搬到一半被重置：這次搬運不算了，回應也要收回（rtl/sva/dma_sva.sv 的 ack_needs_req 抓到的）
        left = 0;
        overflow = refused = fault = false;
    }

    // 這個週期的外部記憶體：看 RTL 要什麼，決定給不給。
    void respond(const ByteAccess& mem) {
        dut->mem_ack = 0;
        if (!dut->mem_req) return;
        if (left == 0) {  // 新的一次搬運
            left = dut->mem_bytes;
            wait = 16;
            ++transfers;
            bytes += left;
        }
        if (wait > 0) {
            --wait;
            return;
        }
        if (dut->mem_write && !dut->mem_wvalid) return;  // 要寫的資料還沒從 SRAM 讀出來（規格第 9 節先等 16 個週期，不會遇到）
        dut->mem_ack = 1;
        ++beats;
        for (uint32_t i = 0; i < 8; ++i) {
            if (!dut->mem_strb[i]) continue;
            uint8_t v = dut->mem_write ? dut->mem_wdata[i] : uint8_t{0};
            if (!mem(dut->mem_addr + i, dut->mem_write, v)) fault = true;
            if (!dut->mem_write) dut->mem_rdata[i] = v;
        }
        left -= std::min<uint32_t>(left, 8);
    }

    bool tick(const ByteAccess& mem) {
        dut->eval();
        respond(mem);
        dut->eval();
        for (size_t i = 0; i < static_cast<size_t>(kArrayN); ++i) {
            const size_t at = dut->acc_addr + i;
            if (dut->acc_valid[i] && at < acc.size()) acc[at] = static_cast<int64_t>(dut->acc[i] << 31) >> 31;  // 33 位元有號數
        }
        ++cycles;
        compute += dut->stage == kStageCompute;
        const bool done = dut->done;
        if (done) overflow = dut->overflow, refused = dut->refused;
        edge();
        if (done) dut->mem_ack = 0;
        return done;
    }
};

RtlEngine::RtlEngine() : impl_(std::make_unique<Impl>()) {}
RtlEngine::~RtlEngine() = default;
bool RtlEngine::overflow() const { return impl_->overflow; }
bool RtlEngine::refused() const { return impl_->refused; }
bool RtlEngine::memory_fault() const { return impl_->fault; }
void RtlEngine::reset() { impl_->reset(); }
bool RtlEngine::tick(const ByteAccess& mem) { return impl_->tick(mem); }

void RtlEngine::start(const LayerConfig& c, uint32_t record_addr, uint32_t in_addr, uint32_t out_addr,
                      const DmaWindow& window) {
    Vnpu_core& d = *impl_->dut;
    if (!d.ready) throw std::logic_error("RtlEngine::start：上一層還沒做完");
    d.use_ppu = c.use_ppu;
    d.average = c.average;
    put(d.record_addr, record_addr, 32);
    put(d.in_addr, in_addr, 32);
    put(d.out_addr, out_addr, 32);
    put(d.record_bytes, c.record_bytes, 14);
    put(d.header_bytes, c.header_bytes, 14);
    put(d.in_bytes, c.in_bytes, 14);
    put(d.in_whole, c.in_whole, 23);
    d.dma_base = window.base;
    d.dma_limit = window.limit;
    put(d.out_bytes, c.out_bytes, 14);
    put(d.dim_p, c.dim_p, 9);
    put(d.dim_k, c.dim_k, 14);
    put(d.dim_m, c.dim_m, 11);
    put(d.groups, c.groups, 11);
    put(d.in_h, c.in_h, 11);
    put(d.in_w, c.in_w, 11);
    put(d.out_h, c.out_h, 11);
    put(d.out_w, c.out_w, 11);
    put(d.filter_h, c.filter_h, 11);
    put(d.filter_w, c.filter_w, 14);
    put(d.filter_c, c.filter_c, 14);
    put(d.stride_h, c.stride_h, 14);
    put(d.stride_w, c.stride_w, 14);
    put(d.first_iy, c.first_iy, 16);
    put(d.first_ix, c.first_ix, 16);
    // 位址只留緩衝區的 13 位元；負的位移繞一圈還是對的（rtl/addr_gen.sv）。
    put(d.first_org, c.first_org, 13);
    put(d.pixel_step, c.pixel_step, 13);
    put(d.row_step, c.row_step, 13);
    put(d.org_dx, c.org_dx, 13);
    put(d.org_dy, c.org_dy, 13);
    put(d.weights_at, c.weights_at, 13);
    put(d.weight_dk, c.weight_dk, 13);
    put(d.weight_dm, c.weight_dm, 13);
    put(d.out_channels, c.out_channels, 13);
    put(d.in_zp, c.in_zp, 8);
    put(d.out_zp, c.out_zp, 8);
    put(d.act_min, c.act_min, 8);
    put(d.act_max, c.act_max, 8);
    impl_->overflow = impl_->refused = impl_->fault = false;
    d.start = 1;
    impl_->edge();
    d.start = 0;
}

void RtlEngine::check(const NpuConfig& cfg) const {
    if (cfg.n != kArrayN || cfg.ibuf > kBufferBytes || cfg.wbuf > kBufferBytes || cfg.obuf > kBufferBytes || cfg.acc_rows > kAccRows)
        throw std::invalid_argument("RTL 的硬體參數編譯時就定了：N = 8、緩衝區各最多 8192 位元組");
}

void check_rtl_fits(const LayerGeometry& g, const NpuConfig& cfg) {
    const TilePlan plan = plan_tiles(g, cfg);  // 連最小的塊都放不下時丟 NpuError
    if (plan.tiles.size() != 1)
        throw NpuError(NPU_ERR_TOO_LARGE, std::string(layer_name(g.type)) + "：整層放不進緩衝區，要切成 " +
                                              std::to_string(plan.tiles.size()) + " 塊；RTL 不切塊（規格第 8 節）");
}

LayerOutput RtlEngine::run_layer(const Layer& L, const Tensor<int8_t>& input, const NpuConfig& cfg, LayerStats* stats,
                                 const std::string& wave) {
    const LayerGeometry g = layer_geometry(L, input);
    check(cfg);
    check_rtl_fits(g, cfg);
    const LayerConfig c = layer_config(L, g);
    // 自己的一小塊外部記憶體：層紀錄、輸入、輸出依序放，各自從 8 的倍數開始。標頭 RTL 不看，留 0。
    const auto align = [](size_t n) { return (n + 7) / 8 * 8; };
    const size_t in_at = align(static_cast<size_t>(c.record_bytes)), out_at = in_at + align(input.data().size());
    std::vector<uint8_t> ram(out_at + static_cast<size_t>(c.out_bytes), 0);
    const std::vector<uint8_t> params = weight_buffer(L);
    std::copy(params.begin(), params.end(), ram.begin() + c.header_bytes);
    std::transform(input.data().begin(), input.data().end(), ram.begin() + static_cast<std::ptrdiff_t>(in_at),
                   [](int8_t v) { return static_cast<uint8_t>(v); });
    const ByteAccess mem = [&](uint32_t addr, bool write, uint8_t& v) {
        if (addr >= ram.size()) return false;
        if (write) ram[addr] = v;
        else v = ram[addr];
        return true;
    };

    Impl& m = *impl_;
    if (!wave.empty()) {
        // FST 的 open() 失敗時不會說。先自己開一次：目錄、寫不進去的檔案在這裡就會失敗；舊的內容也清掉。
        if (!std::ofstream(wave, std::ios::binary | std::ios::trunc)) throw std::runtime_error("波形檔開不起來：" + wave);
        m.wave = std::make_unique<VerilatedFstC>();
        m.ctx.time(0);  // 波形從這一層開始算，不接著前面幾層
        m.dut->trace(m.wave.get(), 99);
        m.wave->open(wave.c_str());
        if (!m.wave->isOpen()) {
            m.wave.reset();
            throw std::runtime_error("波形檔開不起來：" + wave);
        }
    }
    m.cycles = m.compute = m.beats = m.transfers = m.bytes = 0;
    m.acc.assign(c.use_ppu ? 0 : static_cast<size_t>(c.out_bytes), 0);
    start(c, 0, static_cast<uint32_t>(in_at), static_cast<uint32_t>(out_at), {});
    while (!m.tick(mem)) {
        if (m.cycles > (uint64_t{1} << 32)) throw std::logic_error("RtlEngine：這一層一直沒有做完");
    }
    if (m.wave) {
        m.edge();  // 多錄一個週期，看得到做完之後的樣子
        m.wave->close();
        m.wave.reset();
        std::error_code ec;
        const auto size = std::filesystem::file_size(wave, ec);
        if (ec || size == 0) throw std::runtime_error("波形檔沒有寫進去：" + wave);
    }
    if (m.refused) throw std::logic_error("RtlEngine：視窗全開，RTL 卻說這一層在視窗外");
    if (m.fault) throw std::logic_error("RtlEngine：RTL 存取了這一層以外的位址");
    if (m.overflow) throw std::overflow_error(std::string(layer_name(L.type)) + "：累加器超出 int32（docs/quant-spec.md 第 7.4 節）");

    const Shape os = L.type == LayerType::FullyConnected ? Shape{1, 1, 1, g.cout} : Shape{1, g.oh, g.ow, g.cout};
    LayerOutput out{Tensor<int8_t>(os), std::nullopt};
    std::transform(ram.begin() + static_cast<std::ptrdiff_t>(out_at), ram.end(), out.out.data().begin(),
                   [](uint8_t v) { return static_cast<int8_t>(v); });
    if (!c.use_ppu) {
        out.acc = Tensor<int32_t>(os);
        std::transform(m.acc.begin(), m.acc.end(), out.acc->data().begin(), [](int64_t v) { return static_cast<int32_t>(v); });
    }
    if (stats) {
        stats->compute_cycles = m.compute;
        stats->transfer_cycles = m.beats;
        stats->total_cycles = m.cycles;
        stats->wait_cycles = m.cycles - m.compute - m.beats;
        stats->ext_bytes = m.bytes;
        stats->tiles = 1;
        // 有用的乘加次數是層的性質，不是電路數得出來的：照規格 4.2 算。
        const auto macs = static_cast<uint64_t>(c.dim_p) * static_cast<uint64_t>(c.dim_k) * static_cast<uint64_t>(c.dim_m) *
                          static_cast<uint64_t>(c.groups);
        stats->useful_macs = c.use_ppu ? 0 : macs;
    }
    return out;
}

std::vector<LayerOutput> RtlEngine::run_model(const Model& model, const Tensor<int8_t>& input, const NpuConfig& cfg,
                                              std::vector<LayerStats>* stats, const std::string& wave, int wave_layer) {
    if (input.shape().n != 1) throw std::invalid_argument("NPU 一次只算 1 張（暫存器沒有批次維度）");
    std::vector<LayerOutput> outs;
    if (stats) stats->assign(model.layers().size(), LayerStats{});
    for (size_t k = 0; k < model.layers().size(); ++k) {
        const Tensor<int8_t>& in = k == 0 ? input : outs[k - 1].out;
        const std::string file = static_cast<int>(k) == wave_layer ? wave : std::string();
        try {
            outs.push_back(run_layer(model.layers()[k], in, cfg, stats ? &(*stats)[k] : nullptr, file));
        } catch (const NpuError& e) {
            throw NpuError(e.code, "第 " + std::to_string(k) + " 層 " + e.what());
        } catch (const std::overflow_error& e) {
            throw std::overflow_error("第 " + std::to_string(k) + " 層 " + e.what());
        }
    }
    return outs;
}

}  // namespace bitexact::npu
