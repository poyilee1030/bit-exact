#include "bitexact/console.h"

namespace bitexact {

namespace {
// ns16550 的暫存器（reg-shift 0：一個暫存器一個位元組）。只做韌體印字需要的兩個。
constexpr uint32_t kThr = 0;  // 寫：Transmit Holding Register（讀的時候是 RBR，沒有輸入就是 0）
constexpr uint32_t kLsr = 5;            // 讀：Line Status Register
constexpr uint32_t kLsrThre = 1u << 5;  // 傳送暫存器空了，可以再寫
constexpr uint32_t kLsrTemt = 1u << 6;  // 整個傳送端都空了
}  // namespace

MemResult Console::read(uint32_t offset, unsigned size, uint32_t& value) {
    if (size != 1) return MemResult::AccessFault;  // Spike 的 reg-io-width 是 1
    // 「送出」是立即完成的，所以 LSR 永遠說傳送端是空的；其他暫存器（中斷、線路設定…）讀成 0。
    value = offset == kLsr ? (kLsrThre | kLsrTemt) : 0;
    return MemResult::Ok;
}

MemResult Console::write(uint32_t offset, unsigned size, uint32_t value) {
    if (size != 1) return MemResult::AccessFault;
    // 只有 THR 會印東西；鮑率、線路設定這些寫了也沒有作用（沒有真的序列埠）。
    if (offset == kThr && out_) std::fputc(static_cast<int>(value & 0xFF), out_);
    return MemResult::Ok;
}

}  // namespace bitexact
