// npu_core 的測試外框：一塊外部記憶體（照規格第 9 節計時），加上「跑一層」。
#pragma once

#include <Vnpu_core.h>

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "bitexact/npu/layer_config.h"
#include "dut.h"

namespace bitexact::rtl_test {

// addr_gen、ppu、npu_core 有同名的接腳：同一個函式填。位址只留低 13 位元（rtl/addr_gen.sv）。
template <class Dut>
void set_window(Dut& d, const npu::LayerConfig& c) {
    const auto addr = [](int64_t v) { return static_cast<uint16_t>(to_bits<13>(v)); };
    d.in_h = static_cast<uint16_t>(c.in_h);
    d.in_w = static_cast<uint16_t>(c.in_w);
    d.out_w = static_cast<uint16_t>(c.out_w);
    d.filter_w = static_cast<uint16_t>(c.filter_w);
    d.stride_h = static_cast<uint16_t>(c.stride_h);
    d.stride_w = static_cast<uint16_t>(c.stride_w);
    d.first_iy = static_cast<uint16_t>(to_bits<16>(c.first_iy));
    d.first_ix = static_cast<uint16_t>(to_bits<16>(c.first_ix));
    d.first_org = addr(c.first_org);
    d.pixel_step = addr(c.pixel_step);
    d.row_step = addr(c.row_step);
    d.org_dx = addr(c.org_dx);
    d.org_dy = addr(c.org_dy);
}

// 一次搬運：RTL 舉起 mem_req 的第一個週期看到的位址與長度，和真的搬了幾筆。
struct Transfer {
    bool write;
    uint32_t addr, bytes;
    int beats;
    bool operator==(const Transfer&) const = default;
};

// 規格第 9 節的外部記憶體：每次搬運先等 16 個週期，之後每個週期一筆 8 個位元組，從任何位址開始都可以。
// stall_seed 不是 0 時換成一塊快慢不定的記憶體：先等 0–20 個週期，每一筆之間再隨機停 0–3 個週期。
class ExternalMemory {
  public:
    // bytes[0] 的位址是 base。
    explicit ExternalMemory(size_t size, uint32_t stall_seed = 0, uint32_t base = 0)
        : bytes(size, 0), base_(base), stall_(stall_seed != 0), rng_(stall_seed) {}
    std::vector<uint8_t> bytes;
    std::vector<Transfer> transfers;
    std::string error;  // 第一個不合約定的地方

    void put(uint32_t addr, const std::vector<uint8_t>& data) { std::copy(data.begin(), data.end(), bytes.begin() + (addr - base_)); }

    // 這個週期的回應：看 RTL 的請求，決定要不要 ack，讀的話把資料放上來。
    template <class Model>
    void respond(Model& d) {
        d.mem_ack = 0;
        for (size_t i = 0; i < 8; ++i) d.mem_rdata[i] = 0xA5;  // 沒有 ack、或沒有效的位元組：垃圾值
        if (!d.mem_req) {
            if (left_ > 0) fail("一次搬運還沒搬完就放下 mem_req");
            return;
        }
        if (left_ == 0) {  // 新的一次
            transfers.push_back({static_cast<bool>(d.mem_write), d.mem_addr, d.mem_bytes, 0});
            left_ = d.mem_bytes;
            next_ = d.mem_addr;
            wait_ = stall_ ? static_cast<int>(rng_() % 21) : 16;
            if (left_ == 0) fail("要求搬 0 個位元組");
        }
        if (wait_ > 0) {
            --wait_;
            return;
        }
        if (d.mem_write && !d.mem_wvalid) return;  // 約定：要寫的資料還沒準備好，就不能 ack
        if (d.mem_addr != next_ || d.mem_write != transfers.back().write) return fail("搬到一半換了位址或方向");
        d.mem_ack = 1;
        for (uint32_t i = 0; i < 8; ++i) {
            if (d.mem_strb[i] != (i < left_)) return fail("mem_strb 和剩下的位元組數不合");
            if (i >= left_) continue;
            const uint32_t at = next_ + i - base_;
            if (at >= bytes.size()) return fail("位址超出外部記憶體");
            if (d.mem_write) bytes[at] = d.mem_wdata[i];
            else d.mem_rdata[i] = bytes[at];
        }
        ++transfers.back().beats;
        next_ += 8;
        left_ = left_ > 8 ? left_ - 8 : 0;
        if (stall_ && left_ > 0) wait_ = static_cast<int>(rng_() % 4);
    }

  private:
    void fail(const char* why) {
        if (error.empty()) error = why;
    }
    uint32_t left_ = 0, next_ = 0;
    int wait_ = 0;
    uint32_t base_;
    bool stall_;
    std::mt19937 rng_;
};

// DMA 視窗，兩端都算在內。
struct Window {
    uint32_t base = 0, limit = 0xFFFFFFFFu;
};

struct LayerRun {
    uint64_t cycles = 0, compute = 0;  // 一層的總週期；其中的計算週期
    bool finished = false;  // 在期限內看到 done
    bool overflow = false;
    bool refused = false;   // 被 DMA 視窗擋下
    bool untouched = true;  // 外部記憶體跑完之後一個位元組都沒變
    std::vector<Transfer> transfers;
    std::string memory_error;
    std::vector<int64_t> acc;  // 照 OBUF 的位址排；和輸出一樣是 NHWC（池化、ReLU 沒有，都是 0）
    std::vector<int> writes;   // OBUF 的每個位址寫了幾次累加值：每個都要剛好 1 次
    int stray = 0;             // 寫到輸出範圍以外幾次：要是 0
    std::vector<int8_t> out;   // 外部記憶體裡的輸出區
    std::vector<uint8_t> guard;  // 輸出區後面的 8 個位元組：不能被動到（原本是 0xCC）
};

// 三塊資料放在外部記憶體的哪裡。
struct Places {
    uint32_t base, record, input, output;
};

class LayerDut {
  public:
    // 故意不對齊 8 位元組：這個玩具記憶體可以從任何位址開始。
    static constexpr uint32_t kRecord = 0x0004, kInput = 0x4001, kOutput = 0x8003;

    explicit LayerDut(const std::string& name) : dut_(name) {
        reset();
    }
    // 重置一個週期。做到一半的層就此中止。
    void reset() {
        dut_->mem_ack = 0;
        dut_->rst_n = 0;
        dut_.tick();
        dut_->rst_n = 1;
    }
    int assertion_errors() const { return dut_.errors(); }
    uint64_t now() const { return dut_.now(); }
    void ignore_assertions() { dut_.expect_errors = true; }  // 縮短時：已經知道會錯，不要每次都記一筆失敗
    // 做完了，而且輸出區後面的記號還在。
    static bool clean(const LayerRun& r) { return r.finished && r.memory_error.empty() && r.guard == std::vector<uint8_t>(8, 0xCC); }
    // record：整筆層紀錄。limit：超過這麼多週期還沒 done 就停，不讓壞掉的 RTL 卡住測試。
    // swap_at：第幾個週期換掉位址、長度與視窗的接腳（模仿檢查完才被改掉）。
    LayerRun run(const npu::LayerConfig& c, const std::vector<uint8_t>& record, const std::vector<int8_t>& input, uint64_t limit,
                 uint32_t stall_seed = 0, const Places& at_addr = {0, kRecord, kInput, kOutput}, const Window& window = {}, uint64_t swap_at = UINT64_MAX) {
        ExternalMemory mem(0x10000, stall_seed, at_addr.base);
        mem.put(at_addr.record, record);
        mem.put(at_addr.input, {input.begin(), input.end()});
        const auto out_bytes = static_cast<size_t>(c.out_bytes);
        mem.put(at_addr.output, std::vector<uint8_t>(out_bytes + 8, 0xCC));
        const std::vector<uint8_t> before = mem.bytes;
        configure(c);
        dut_->dma_base = window.base;
        dut_->dma_limit = window.limit;
        dut_->record_addr = at_addr.record;
        dut_->in_addr = at_addr.input;
        dut_->out_addr = at_addr.output;
        LayerRun r;
        r.acc.assign(out_bytes, 0);
        r.writes.assign(out_bytes, 0);
        dut_->start = 1;
        dut_.tick();
        dut_->start = 0;
        for (; !r.finished && r.cycles < limit; ++r.cycles) {
            if (r.cycles == swap_at) {  // 啟動之後才換掉位址、長度與視窗的接腳：電路要照啟動時的那一份走
                dut_->record_addr = dut_->in_addr = dut_->out_addr = 0x66666660u;
                dut_->record_bytes = dut_->in_bytes = dut_->out_bytes = 0x1FFF;
                dut_->in_whole = 1;
                dut_->dma_base = 0;
                dut_->dma_limit = 0xFFFFFFFFu;
            }
            dut_.settle();  // 先看它要什麼，再回應（同一個週期）
            mem.respond(*dut_);
            dut_.settle();
            for (size_t i = 0; i < 8; ++i) {
                const size_t at = dut_->acc_addr + i;
                if (!dut_->acc_valid[i]) continue;
                if (at >= out_bytes) {
                    ++r.stray;
                    continue;
                }
                r.acc[at] = static_cast<int64_t>(dut_->acc[i] << 31) >> 31;  // 33 位元有號數
                ++r.writes[at];
            }
            r.compute += dut_->stage == 4;  // COMPUTE
            r.overflow = dut_->overflow;
            r.refused = dut_->refused;
            r.finished = dut_->done;
            dut_.tick();
        }
        dut_->mem_ack = 0;
        r.untouched = mem.bytes == before;
        const auto from = mem.bytes.begin() + (at_addr.output - at_addr.base);
        r.out.assign(from, from + static_cast<std::ptrdiff_t>(out_bytes));
        r.guard.assign(from + static_cast<std::ptrdiff_t>(out_bytes), from + static_cast<std::ptrdiff_t>(out_bytes) + 8);
        r.transfers = mem.transfers;
        r.memory_error = mem.error;
        return r;
    }

  private:
    void configure(const npu::LayerConfig& c) {
        set_window(*dut_, c);
        const auto addr = [](int v) { return static_cast<uint16_t>(to_bits<13>(v)); };
        const auto byte = [](int v) { return static_cast<uint8_t>(to_bits<8>(v)); };
        dut_->use_ppu = c.use_ppu;
        dut_->average = c.average;
        dut_->filter_h = static_cast<uint16_t>(c.filter_h);
        dut_->filter_c = static_cast<uint16_t>(c.filter_c);
        dut_->out_h = static_cast<uint16_t>(c.out_h);
        dut_->dim_p = static_cast<uint16_t>(c.dim_p);
        dut_->dim_k = static_cast<uint16_t>(c.dim_k);
        dut_->dim_m = static_cast<uint16_t>(c.dim_m);
        dut_->groups = static_cast<uint16_t>(c.groups);
        dut_->weights_at = addr(c.weights_at);
        dut_->weight_dk = addr(c.weight_dk);
        dut_->weight_dm = addr(c.weight_dm);
        dut_->out_channels = addr(c.out_channels);
        dut_->in_zp = byte(c.in_zp);
        dut_->out_zp = byte(c.out_zp);
        dut_->act_min = byte(c.act_min);
        dut_->act_max = byte(c.act_max);
        dut_->record_bytes = static_cast<uint16_t>(c.record_bytes);
        dut_->header_bytes = static_cast<uint16_t>(c.header_bytes);
        dut_->in_bytes = static_cast<uint16_t>(c.in_bytes);
        dut_->in_whole = to_bits<23>(c.in_whole);
        dut_->out_bytes = static_cast<uint16_t>(c.out_bytes);
    }
    ClockedDut<Vnpu_core> dut_;
};

}  // namespace bitexact::rtl_test
