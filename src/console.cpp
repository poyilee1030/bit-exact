#include "bitexact/console.h"

namespace bitexact {

namespace {
// ns16550 的暫存器（reg-shift 0：一個暫存器一個位元組）。行為照 Spike 的 riscv/ns16550.cc，
// 只是沒有輸入（終端機的鍵盤）、沒有中斷線（模型沒有中斷控制器）。
constexpr uint32_t kRbrThr = 0;  // 讀 RBR、寫 THR；DLAB = 1 時是除數低位元組 DLL
constexpr uint32_t kIer = 1;     // DLAB = 1 時是除數高位元組 DLM
constexpr uint32_t kIirFcr = 2;  // 讀 IIR、寫 FCR
constexpr uint32_t kLcr = 3;
constexpr uint32_t kMcr = 4;
constexpr uint32_t kLsr = 5;
constexpr uint32_t kMsr = 6;
constexpr uint32_t kScr = 7;

constexpr uint8_t kLcrDlab = 0x80;
constexpr uint8_t kMcrLoop = 0x10;
constexpr uint8_t kIerRdi = 0x01;
constexpr uint8_t kIerThri = 0x02;
constexpr uint8_t kFcrClearRcvr = 0x02;
constexpr uint8_t kLsrDr = 0x01;
// 「送出」立即完成：THRE（傳送暫存器空了）與 TEMT（整個傳送端空了）永遠是 1。
constexpr uint8_t kLsrTxEmpty = 0x60;
constexpr uint8_t kMsrValue = 0xB0;  // DCD | DSR | CTS
constexpr std::size_t kRxQueueSize = 64;
}  // namespace

uint8_t Console::iir() const {
    // Spike 的 update_interrupt：兩種中斷的編號直接 OR；沒有就是 0x01。讀值再 OR 上 FIFO 位元。
    uint8_t pending = 0;
    if ((ier_ & kIerRdi) && !rx_.empty()) pending |= 0x04;
    if (ier_ & kIerThri) pending |= 0x02;  // 傳送端永遠是空的
    return static_cast<uint8_t>((pending ? pending : 0x01) | 0xC0);
}

MemResult Console::read(uint32_t offset, unsigned size, uint32_t& value) {
    if (size != 1) return MemResult::AccessFault;  // Spike 的 reg-io-width 是 1
    switch (offset & 7) {
        case kRbrThr:
            if (lcr_ & kLcrDlab) {
                value = dll_;
            } else if (rx_.empty()) {
                value = 0;
            } else {
                value = rx_.front();
                rx_.pop_front();
            }
            break;
        case kIer: value = (lcr_ & kLcrDlab) ? dlm_ : ier_; break;
        case kIirFcr: value = iir(); break;
        case kLcr: value = lcr_; break;
        case kMcr: value = mcr_; break;
        case kLsr: value = kLsrTxEmpty | (rx_.empty() ? 0 : kLsrDr); break;
        case kMsr: value = kMsrValue; break;
        default: value = scr_; break;  // kScr
    }
    return MemResult::Ok;
}

MemResult Console::write(uint32_t offset, unsigned size, uint32_t value) {
    if (size != 1) return MemResult::AccessFault;
    const auto v = static_cast<uint8_t>(value & 0xFF);
    switch (offset & 7) {
        case kRbrThr:
            if (lcr_ & kLcrDlab) {
                dll_ = v;
            } else if (mcr_ & kMcrLoop) {
                if (rx_.size() < kRxQueueSize) rx_.push_back(v);
            } else if (out_) {
                std::fputc(v, out_);
            }
            break;
        case kIer:
            if (lcr_ & kLcrDlab) {
                dlm_ = v;
            } else {
                ier_ = v & 0x0F;
            }
            break;
        case kIirFcr:
            if (v & kFcrClearRcvr) rx_.clear();
            break;
        case kLcr: lcr_ = v; break;
        case kMcr: mcr_ = v; break;
        case kScr: scr_ = v; break;
        default: break;  // LSR、MSR：寫了不理
    }
    return MemResult::Ok;
}

}  // namespace bitexact
