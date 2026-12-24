#include "bitexact/clint.h"

namespace bitexact {

namespace {
// 64 位元的暫存器分成兩個 32 位元讀寫（RV32 只能這樣）。
uint32_t half(uint64_t v, bool high) {
    return static_cast<uint32_t>(high ? v >> 32 : v);
}
uint64_t with_half(uint64_t v, bool high, uint32_t x) {
    return high ? (v & 0xFFFFFFFFu) | uint64_t{x} << 32 : (v & ~uint64_t{0xFFFFFFFF}) | x;
}
}  // namespace

MemResult Clint::read(uint32_t offset, unsigned size, uint32_t& value) {
    if (size != 4) return MemResult::AccessFault;
    switch (offset) {
        case kMsip: value = msip_; return MemResult::Ok;
        case kMtimecmp:
        case kMtimecmp + 4: value = half(mtimecmp_, offset != kMtimecmp); return MemResult::Ok;
        case kMtime:
        case kMtime + 4: value = half(mtime_, offset != kMtime); return MemResult::Ok;
        default: return MemResult::AccessFault;
    }
}

MemResult Clint::write(uint32_t offset, unsigned size, uint32_t value) {
    if (size != 4) return MemResult::AccessFault;
    switch (offset) {
        case kMsip: msip_ = value & 1; return MemResult::Ok;  // 其他位元固定 0
        case kMtimecmp:
        case kMtimecmp + 4: mtimecmp_ = with_half(mtimecmp_, offset != kMtimecmp, value); return MemResult::Ok;
        case kMtime:
        case kMtime + 4: mtime_ = with_half(mtime_, offset != kMtime, value); return MemResult::Ok;
        default: return MemResult::AccessFault;
    }
}

}  // namespace bitexact
