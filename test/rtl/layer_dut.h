// npu_core 的測試外框（Step 24）：把一層放進緩衝區、跑、把輸出讀回來。
#pragma once

#include <Vnpu_core.h>

#include <cstdint>
#include <string>
#include <vector>

#include "bitexact/npu/layer_config.h"
#include "bitexact/npu/tensor.h"
#include "dut.h"

namespace bitexact::rtl_test {

// 位址產生器與 npu_core 有同名的接腳：同一個函式填。位址只留低 13 位元（rtl/addr_gen.sv）。
template <class Dut>
void set_addr_config(Dut& d, const npu::LayerConfig& c) {
    const auto addr = [](int64_t v) { return static_cast<uint16_t>(to_bits<13>(v)); };
    d.in_h = static_cast<uint16_t>(c.in_h);
    d.in_w = static_cast<uint16_t>(c.in_w);
    d.out_w = static_cast<uint16_t>(c.out_w);
    d.filter_w = static_cast<uint16_t>(c.filter_w);
    d.filter_c = static_cast<uint16_t>(c.filter_c);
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

struct LayerRun {
    uint64_t cycles = 0;  // 計算週期：start 之後的第一個週期到 done
    bool overflow = false;
    std::vector<int64_t> acc;     // 照 OBUF 的位址排；和輸出一樣是 NHWC
    std::vector<int> writes;      // OBUF 的每個位址寫了幾次：每個都要剛好 1 次
    int stray = 0;                // 寫到輸出範圍以外幾次：要是 0
    std::vector<int8_t> out;
};

class LayerDut {
  public:
    explicit LayerDut(const std::string& name) : dut_(name) {
        dut_->rst_n = 0;
        dut_.tick();
        dut_->rst_n = 1;
    }
    // limit：超過這麼多週期還沒 done 就停（cycles = limit），不讓壞掉的 RTL 卡住測試。
    LayerRun run(const npu::LayerConfig& c, const std::vector<uint8_t>& wbuf, const std::vector<int8_t>& input,
                 size_t out_bytes, uint64_t limit) {
        load(wbuf, dut_->wbuf_we);
        load({input.begin(), input.end()}, dut_->ibuf_we);
        set_addr_config(*dut_, c);
        const auto addr = [](int v) { return static_cast<uint16_t>(to_bits<13>(v)); };
        dut_->dim_p = static_cast<uint16_t>(c.dim_p);
        dut_->dim_k = static_cast<uint16_t>(c.dim_k);
        dut_->dim_m = static_cast<uint16_t>(c.dim_m);
        dut_->groups = static_cast<uint16_t>(c.groups);
        dut_->weights_at = addr(c.weights_at);
        dut_->weight_dk = addr(c.weight_dk);
        dut_->weight_dm = addr(c.weight_dm);
        dut_->out_channels = addr(c.out_channels);
        dut_->in_zp = static_cast<uint8_t>(to_bits<8>(c.in_zp));
        dut_->out_zp = static_cast<uint8_t>(to_bits<8>(c.out_zp));
        dut_->act_min = static_cast<uint8_t>(to_bits<8>(c.act_min));
        dut_->act_max = static_cast<uint8_t>(to_bits<8>(c.act_max));
        LayerRun r;
        r.acc.assign(out_bytes, 0);
        r.writes.assign(out_bytes, 0);
        dut_->start = 1;
        dut_.tick();
        dut_->start = 0;
        for (bool done = false; !done && r.cycles < limit; ++r.cycles) {
            dut_.settle();
            for (size_t i = 0; i < 8; ++i) {
                const size_t at = dut_->obuf_addr + i;
                if (!dut_->obuf_we[i]) continue;
                if (at >= out_bytes) {
                    ++r.stray;
                    continue;
                }
                r.acc[at] = static_cast<int64_t>(dut_->acc[i] << 31) >> 31;  // 33 位元有號數
                ++r.writes[at];
            }
            r.overflow = dut_->overflow;  // 一旦舉起就到 start 才放下：看最後一個週期的就夠
            done = dut_->done;
            dut_.tick();
        }
        for (size_t at = 0; at < out_bytes; at += 8) {
            dut_->out_addr = static_cast<uint16_t>(at);
            dut_.settle();
            for (size_t i = 0; i < 8 && at + i < out_bytes; ++i) r.out.push_back(static_cast<int8_t>(dut_->out_data[i]));
        }
        return r;
    }

  private:
    template <class Enable>
    void load(const std::vector<uint8_t>& bytes, Enable& we) {  // 一個週期寫 8 個位元組，和 DMA 一樣
        for (size_t at = 0; at < bytes.size(); at += 8) {
            dut_->load_addr = static_cast<uint16_t>(at);
            for (size_t i = 0; i < 8; ++i) {
                we[i] = at + i < bytes.size();
                dut_->load_data[i] = at + i < bytes.size() ? bytes[at + i] : 0;
            }
            dut_.tick();
        }
        for (size_t i = 0; i < 8; ++i) we[i] = 0;
    }
    ClockedDut<Vnpu_core> dut_;
};

}  // namespace bitexact::rtl_test
