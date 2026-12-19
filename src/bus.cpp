#include "bitexact/bus.h"

#include <stdexcept>

namespace bitexact {

namespace {
// 區間的終點用 64 位元算：放在 0xFFFFFFF0、大小 0x10 的裝置，終點是 2^32，32 位元裝不下。
uint64_t end_of(uint32_t base, uint64_t size) {
    return uint64_t{base} + size;
}
}  // namespace

void SystemBus::map(uint32_t base, Device& dev) {
    const uint32_t size = dev.size();
    if (size == 0) throw std::invalid_argument("SystemBus::map: 裝置大小是 0");
    if (end_of(base, size) > (uint64_t{1} << 32))
        throw std::invalid_argument("SystemBus::map: 超出 32 位元位址空間");
    for (const Region& r : regions_) {
        // 兩個半開區間 [base, end) 重疊 ⇔ 各自的起點都在對方的終點之前。
        if (base < end_of(r.base, r.size) && r.base < end_of(base, size))
            throw std::invalid_argument("SystemBus::map: 和已經放好的裝置重疊");
    }
    regions_.push_back({base, size, &dev});
}

SystemBus::Region* SystemBus::find(uint32_t addr, unsigned size) {
    for (Region& r : regions_) {
        if (addr >= r.base && end_of(addr, size) <= end_of(r.base, r.size)) return &r;
    }
    return nullptr;
}

MemResult SystemBus::read(uint32_t addr, unsigned size, uint32_t& value) {
    Region* r = find(addr, size);
    if (r == nullptr) return MemResult::AccessFault;
    return r->dev->read(addr - r->base, size, value);  // 裝置只看到相對位移
}

MemResult SystemBus::write(uint32_t addr, unsigned size, uint32_t value) {
    Region* r = find(addr, size);
    if (r == nullptr) return MemResult::AccessFault;
    return r->dev->write(addr - r->base, size, value);
}

}  // namespace bitexact
