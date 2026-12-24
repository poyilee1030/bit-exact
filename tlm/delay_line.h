// tlm/delay_line.h — 斜切延遲線，SystemC 版（Step 39）：和 rtl/skew_delay.sv 同一個功能，第 r 列晚 r 個週期。
//
// 每一個正反器是一個 SC_METHOD：時脈上升緣時被叫一次，讀前一格、寫自己。同一個上升緣有很多個正反器要更新，
// SystemC 一次只能跑一個，先後順序標準沒有規定。sc_signal 讓順序不重要：write() 只是登記，
// 這一輪的程序都跑完了，新值才一起換上（下一個 delta cycle 才讀得到）。SystemVerilog 的 <= 是同一件事。
//
// Reg 換成 PlainReg 就是「忘了用 sc_signal」的版本，結果會跟著順序變（test/tlm/test_delay_line.cpp）。
#pragma once

#include <systemc>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bitexact::tlm {

// 介面和 sc_signal 一樣，但是寫了馬上看得到：一般的 C++ 變數。
class PlainReg {
  public:
    explicit PlainReg(const char* = "") {}
    void write(int32_t v) { v_ = v; }
    int32_t read() const { return v_; }

  private:
    int32_t v_ = 0;
};

enum class Order { ForwardFirst, BackwardFirst };  // 登記程序的順序：從第一格往後，或反過來（不等於執行的順序）

template <class Reg = sc_core::sc_signal<int32_t>>
class DelayLine : public sc_core::sc_module {
  public:
    sc_core::sc_in<bool> clk{"clk"};
    sc_core::sc_in<bool> rst_n{"rst_n"};  // 同步重置，低電位有效
    sc_core::sc_vector<sc_core::sc_in<int32_t>> d;
    sc_core::sc_vector<sc_core::sc_out<int32_t>> q;

    DelayLine(const sc_core::sc_module_name& name, size_t rows, Order order = Order::ForwardFirst)
        : sc_core::sc_module(name), d("d", rows), q("q", rows) {
        // 第 r 列有 r 格。輸出是組合邏輯：第 0 列直接接輸入，其他列接最後一格。
        for (size_t r = 1; r < rows; ++r) {
            auto& row = stage_.emplace_back();
            for (size_t i = 0; i < r; ++i)
                row.push_back(std::make_unique<Reg>(("s" + std::to_string(r) + "_" + std::to_string(i)).c_str()));
        }
        for (size_t r = 1; r < rows; ++r)
            for (size_t k = 0; k < r; ++k) add_flop(r, order == Order::ForwardFirst ? k : r - 1 - k);
        for (size_t r = 0; r < rows; ++r) add_output(r);
    }

  private:
    // 正反器：時脈上升緣動作。
    void add_flop(size_t r, size_t i) {
        sc_core::sc_spawn_options opt;
        opt.spawn_method();
        opt.dont_initialize();
        opt.set_sensitivity(&clk.pos());
        sc_core::sc_spawn([this, r, i] {
            auto& row = stage_[r - 1];
            row[i]->write(!rst_n.read() ? 0 : i == 0 ? d[r].read() : row[i - 1]->read());
            changed_.notify(sc_core::SC_ZERO_TIME);
        }, sc_core::sc_gen_unique_name("flop"), &opt);
    }
    void add_output(size_t r) {
        sc_core::sc_spawn_options opt;
        opt.spawn_method();
        if (r == 0) opt.set_sensitivity(&d[0]);
        else opt.set_sensitivity(&changed_);
        sc_core::sc_spawn([this, r] { q[r].write(r == 0 ? d[0].read() : stage_[r - 1][r - 1]->read()); },
                          sc_core::sc_gen_unique_name("out"), &opt);
    }

    std::vector<std::vector<std::unique_ptr<Reg>>> stage_;  // stage_[r - 1][i]：第 r 列的第 i 格
    sc_core::sc_event changed_;
};

}  // namespace bitexact::tlm
