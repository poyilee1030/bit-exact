#include "bitexact/ram.h"

#include <stdexcept>

namespace bitexact {

Ram::Ram(uint32_t size) : bytes_(size) {}  // vector 的元素一律初始化成 0

uint32_t Ram::size() const {
    return static_cast<uint32_t>(bytes_.size());
}

MemResult Ram::read(uint32_t offset, unsigned size, uint32_t& value) {
    if (uint64_t{offset} + size > bytes_.size()) return MemResult::AccessFault;
    value = 0;
    for (unsigned k = 0; k < size; ++k) {
        value |= uint32_t{bytes_[offset + k]} << (8 * k);  // 小端序：低位址 = 低位元組
    }
    return MemResult::Ok;
}

MemResult Ram::write(uint32_t offset, unsigned size, uint32_t value) {
    if (uint64_t{offset} + size > bytes_.size()) return MemResult::AccessFault;
    for (unsigned k = 0; k < size; ++k) {
        bytes_[offset + k] = static_cast<uint8_t>(value >> (8 * k));  // 只寫 size 個位元組
    }
    return MemResult::Ok;
}

void Ram::load(uint32_t offset, const std::vector<uint8_t>& bytes) {
    if (offset > bytes_.size() || bytes.size() > bytes_.size() - offset)
        throw std::out_of_range("Ram::load: 超出 RAM 範圍");
    for (size_t k = 0; k < bytes.size(); ++k) bytes_[offset + k] = bytes[k];
}

}  // namespace bitexact
