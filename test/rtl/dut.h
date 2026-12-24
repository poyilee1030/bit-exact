// RTL 測試的共用外框：一個 Verilator 產生的類別，加上「撥時脈」與「錄波形」。
//
// Verilator 把模組變成一個 C++ 類別：每個輸入、輸出是一個公開的成員變數，eval() 讓電路照目前的輸入算到穩定。
// 它自己不會動時間；什麼時候換輸入、什麼時候撥時脈，全部由測試程式決定。
#pragma once

#include <gtest/gtest.h>
#include <verilated.h>
#include <verilated_fst_c.h>
#ifdef BITEXACT_RTL_COVERAGE
#include <verilated_cov.h>
#endif

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>

namespace bitexact::rtl_test {

// 有時脈的模組。一個週期分成三個時刻（單位是波形上的時間，一個週期 10）：
//
//   時間  +0          +5              +10
//         clk 0       clk 0→1（上升緣）  下一個週期
//         換輸入、settle()  正反器換上新值
//         讀輸出
//
// 用法：換輸入 → settle() → 讀輸出 → tick()。讀輸出一定在上升緣之前：那才是「這個週期」的值。
template <class Model>
class ClockedDut {
  public:
    // 環境變數 BITEXACT_WAVES 是一個目錄時，把整段波形錄成 <目錄>/<name>.fst（用 GTKWave 看）。
    explicit ClockedDut(const std::string& name) : name_(name) {
        ctx_.traceEverOn(true);
        // 斷言（rtl/sva/）違規時：印出訊息、繼續跑，由下面的 tick() 記成測試失敗。預設是整個程式停掉。
        ctx_.fatalOnError(false);
        ctx_.errorLimit(std::numeric_limits<int>::max());
        model_ = std::make_unique<Model>(&ctx_);
        if (const char* dir = std::getenv("BITEXACT_WAVES")) {
            wave_ = std::make_unique<VerilatedFstC>();
            model_->trace(wave_.get(), 99);
            std::filesystem::create_directories(dir);
            const std::string file = std::string(dir) + "/" + name + ".fst";
            wave_->open(file.c_str());
            // 開檔失敗時 open() 不會說：自己查，免得測試全綠、卻沒有波形。
            if (!std::filesystem::exists(file)) throw std::runtime_error("波形檔開不起來：" + file);
        }
        model_->clk = 0;
    }
    ~ClockedDut() {
        dump();  // 最後一個週期放下 clk 之後的樣子
        model_->final();
#ifdef BITEXACT_RTL_COVERAGE
        // 環境變數 BITEXACT_RTL_COV 是一個目錄時，把這個模組的覆蓋率寫成 <目錄>/<name>.dat（scripts/rtl_coverage.sh）。
        if (const char* dir = std::getenv("BITEXACT_RTL_COV")) {
            std::filesystem::create_directories(dir);
            ctx_.coveragep()->write(std::string(dir) + "/" + name_ + ".dat");
        }
#endif
        if (wave_) wave_->close();
    }
    ClockedDut(const ClockedDut&) = delete;
    ClockedDut& operator=(const ClockedDut&) = delete;

    Model& operator*() { return *model_; }
    Model* operator->() { return model_.get(); }

    // 輸入換好之後，讓組合邏輯算到穩定（時脈不動）。可以換了又換、呼叫很多次。
    void settle() { model_->eval(); }
    // 走完這個週期：上升緣（正反器換上新值），再把 clk 放下。
    // 波形只在這裡錄兩筆：上升緣之前（這個週期最後的輸入與輸出）與之後。同一個時間錄第二筆會被 FST 丟掉，
    // 所以 clk 放下時不錄，留給下一個週期換好輸入之後再錄。
    void tick() {
        settle();
        dump();
        ctx_.timeInc(5);
        model_->clk = 1;
        model_->eval();
        dump();
        ctx_.timeInc(5);
        model_->clk = 0;
        model_->eval();
        if (ctx_.errorCount() > errors_ && !expect_errors) ADD_FAILURE() << "斷言違規：是哪一條、第幾個時間單位，寫在上面 %Error 那一行（rtl/sva/）";
        errors_ = ctx_.errorCount();
    }
    // 從建好到現在幾個週期。斷言的訊息開頭 [38905] 是時間，一個週期 10：週期 3890。
    uint64_t now() const { return ctx_.time() / 10; }
    // 斷言叫了幾次。故意違規的測試把 expect_errors 設成 true，自己數。
    int errors() const { return errors_; }
    bool expect_errors = false;

  private:
    void dump() {
        if (wave_) wave_->dump(ctx_.time());
    }
    std::string name_;
    int errors_ = 0;
    VerilatedContext ctx_;
    std::unique_ptr<Model> model_;
    std::unique_ptr<VerilatedFstC> wave_;
};

// Verilator 的埠是無號整數：9 位元有號數的 −1 讀出來是 0x1FF。進出各轉一次。
template <unsigned W>
constexpr uint32_t to_bits(int64_t v) {
    static_assert(W >= 1 && W <= 32);
    return static_cast<uint32_t>(static_cast<uint64_t>(v) & ((uint64_t{1} << W) - 1));
}
template <unsigned W>
constexpr int32_t from_bits(uint32_t bits) {
    static_assert(W >= 1 && W <= 32);
    const uint32_t sign = uint32_t{1} << (W - 1);
    return static_cast<int32_t>((bits ^ sign) - sign);  // 最高位元是 1 時減掉 2^W
}

}  // namespace bitexact::rtl_test
