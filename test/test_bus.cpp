// SystemBus 的位址解碼與 Ram 裝置。
#include <gtest/gtest.h>

#include <cstdint>
#include <stdexcept>
#include <vector>

#include "bitexact/bus.h"
#include "bitexact/ram.h"

using bitexact::MemResult;
using bitexact::Ram;
using bitexact::SystemBus;

namespace {

// 記下自己被叫到時收到的 offset：用來確認匯流排傳的是「相對位移」而不是絕對位址。
class Probe : public bitexact::Device {
  public:
    explicit Probe(uint32_t size) : size_(size) {}
    uint32_t size() const override { return size_; }
    MemResult read(uint32_t offset, unsigned size, uint32_t& value) override {
        last_offset = offset;
        last_size = size;
        value = 0xC0DE0000u | offset;
        return MemResult::Ok;
    }
    MemResult write(uint32_t offset, unsigned size, uint32_t value) override {
        last_offset = offset;
        last_size = size;
        last_value = value;
        return MemResult::Ok;
    }
    uint32_t last_offset = 0xFFFFFFFF;
    unsigned last_size = 0;
    uint32_t last_value = 0;

  private:
    uint32_t size_;
};

TEST(Ram, LittleEndian) {
    Ram ram(16);
    ASSERT_EQ(ram.write(4, 4, 0x11223344), MemResult::Ok);
    uint32_t v = 0;
    ram.read(4, 1, v);
    EXPECT_EQ(v, 0x44u);
    ram.read(7, 1, v);
    EXPECT_EQ(v, 0x11u);
    ram.read(6, 2, v);
    EXPECT_EQ(v, 0x1122u);
    ram.read(4, 4, v);
    EXPECT_EQ(v, 0x11223344u);
}

TEST(Ram, PartialWritesKeepOtherBytes) {
    Ram ram(8);
    ram.write(0, 4, 0xAAAAAAAA);
    ram.write(1, 1, 0x123456BB);  // 只取低 8 位元
    ram.write(2, 2, 0xFFFFCCDD);  // 只取低 16 位元
    uint32_t v = 0;
    ram.read(0, 4, v);
    EXPECT_EQ(v, 0xCCDDBBAAu);
}

TEST(Ram, StartsZeroedAndLoads) {
    Ram ram(8);
    uint32_t v = 1;
    ram.read(0, 4, v);
    EXPECT_EQ(v, 0u);
    ram.load(2, {0x01, 0x02, 0x03});
    ram.read(0, 4, v);
    EXPECT_EQ(v, 0x02010000u);
    ram.read(4, 1, v);
    EXPECT_EQ(v, 0x03u);
    EXPECT_EQ(ram.size(), 8u);
}

TEST(Ram, LoadOutOfRangeThrows) {
    Ram ram(8);
    EXPECT_THROW(ram.load(6, {1, 2, 3}), std::out_of_range);
    EXPECT_THROW(ram.load(9, {}), std::out_of_range);
    EXPECT_NO_THROW(ram.load(8, {}));
    EXPECT_NO_THROW(ram.load(5, {1, 2, 3}));
}

TEST(SystemBus, DecodesToTheRightDeviceWithOffsets) {
    Probe a(0x100), b(0x10);
    SystemBus bus;
    bus.map(0x1000, a);
    bus.map(0x2000, b);
    uint32_t v = 0;
    ASSERT_EQ(bus.read(0x1004, 4, v), MemResult::Ok);
    EXPECT_EQ(v, 0xC0DE0004u);
    EXPECT_EQ(a.last_offset, 0x4u);
    EXPECT_EQ(a.last_size, 4u);
    ASSERT_EQ(bus.write(0x200C, 2, 0xBEEF), MemResult::Ok);
    EXPECT_EQ(b.last_offset, 0xCu);
    EXPECT_EQ(b.last_size, 2u);
    EXPECT_EQ(b.last_value, 0xBEEFu);
    EXPECT_EQ(a.last_offset, 0x4u);  // a 沒被碰到
}

TEST(SystemBus, UnmappedAddressIsAccessFault) {
    Probe a(0x100);
    SystemBus bus;
    bus.map(0x1000, a);
    uint32_t v = 0;
    EXPECT_EQ(bus.read(0x0FFF, 1, v), MemResult::AccessFault);
    EXPECT_EQ(bus.read(0x1100, 1, v), MemResult::AccessFault);  // 緊接在範圍後面
    EXPECT_EQ(bus.write(0x0, 4, 0), MemResult::AccessFault);
    EXPECT_EQ(a.last_size, 0u);  // 都沒有送到裝置
    // 最後一個位元組在範圍內，跨出去的不行。
    EXPECT_EQ(bus.read(0x10FF, 1, v), MemResult::Ok);
    EXPECT_EQ(bus.read(0x10FE, 4, v), MemResult::AccessFault);
}

TEST(SystemBus, DeviceAtTopOfAddressSpace) {
    Probe top(0x10);
    SystemBus bus;
    bus.map(0xFFFFFFF0, top);
    uint32_t v = 0;
    EXPECT_EQ(bus.read(0xFFFFFFFC, 4, v), MemResult::Ok);
    EXPECT_EQ(top.last_offset, 0xCu);
    EXPECT_EQ(bus.read(0xFFFFFFFE, 4, v), MemResult::AccessFault);  // 會繞回 0，不算數
}

TEST(SystemBus, MapRejectsOverlapAndOverflow) {
    Probe a(0x100), b(0x100), c(0x20);
    SystemBus bus;
    bus.map(0x1000, a);
    EXPECT_THROW(bus.map(0x10FF, b), std::invalid_argument);  // 重疊一個位元組
    EXPECT_THROW(bus.map(0x0F01, b), std::invalid_argument);
    EXPECT_THROW(bus.map(0x1000, b), std::invalid_argument);
    EXPECT_NO_THROW(bus.map(0x1100, b));                          // 剛好接在後面
    EXPECT_THROW(bus.map(0xFFFFFFF0, c), std::invalid_argument);  // 超出 32 位元
    Probe empty(0);
    EXPECT_THROW(bus.map(0x5000, empty), std::invalid_argument);  // 大小 0 的裝置沒有意義
}

TEST(SystemBus, RamThroughBus) {
    Ram ram(0x1000);
    SystemBus bus;
    bus.map(0x80000000, ram);
    ASSERT_EQ(bus.write(0x80000010, 4, 0xA1B2C3D4), MemResult::Ok);
    uint32_t v = 0;
    ASSERT_EQ(bus.read(0x80000012, 2, v), MemResult::Ok);
    EXPECT_EQ(v, 0xA1B2u);
}

}  // namespace
