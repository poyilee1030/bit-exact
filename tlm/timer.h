// tlm/timer.h — 一次性的計時器（Step 39）：start(延遲) 之後時間到了通知 expired；中途可以取消或重設。
//
// 用 SC_THREAD 寫：程序停在 wait() 裡，時間到了或有人改設定才往下走。沒有時脈，中間的時間直接跳過去：
// 等 50 ns 和等 50 小時，花的力氣一樣。
#pragma once

#include <systemc>

namespace bitexact::tlm {

class Timer : public sc_core::sc_module {
  public:
    sc_core::sc_event expired;

    explicit Timer(const sc_core::sc_module_name& name) : sc_core::sc_module(name) {
        SC_HAS_PROCESS(Timer);
        SC_THREAD(run);
    }

    // 從現在起 delay 之後通知；已經在數的話，重新開始。
    void start(sc_core::sc_time delay) {
        armed_ = true;
        deadline_ = sc_core::sc_time_stamp() + delay;
        changed_.notify(sc_core::SC_ZERO_TIME);
    }
    void cancel() {
        armed_ = false;
        changed_.notify(sc_core::SC_ZERO_TIME);
    }
    bool armed() const { return armed_; }

  private:
    void run() {
        for (;;) {
            if (!armed_) {
                wait(changed_);  // 沒有在數：等到有人設定
                continue;
            }
            wait(deadline_ - sc_core::sc_time_stamp(), changed_);  // 時間到，或設定被改了：先發生的叫醒它
            if (armed_ && sc_core::sc_time_stamp() >= deadline_) {
                armed_ = false;
                expired.notify();  // 馬上通知：等著的人在同一個時刻醒來
            }
        }
    }

    bool armed_ = false;
    sc_core::sc_time deadline_;
    sc_core::sc_event changed_;
};

}  // namespace bitexact::tlm
