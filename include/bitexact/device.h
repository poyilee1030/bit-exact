// 匯流排上的裝置（target）：RAM、之後的 tohost（Step 5）、console（Step 9）、NPU（Step 17）。
//
// 每個裝置只看「相對於自己起點的位移（offset）」，不知道自己被放在哪個位址；
// 位址解碼是匯流排的事（bus.h）。
#pragma once

#include <cstdint>

namespace bitexact {

// 一次存取的結果。存取錯誤（沒有裝置、超出範圍、裝置拒絕）在 Hart 那裡變成 access fault 例外。
enum class MemResult : uint8_t { Ok, AccessFault };

class Device {
  public:
    virtual ~Device() = default;
    // 這個裝置佔多少位元組的位址空間。
    virtual uint32_t size() const = 0;
    // size 是 1、2 或 4 位元組；值放在 value 的低位（小端序：offset 的那個位元組是最低位）。
    // 呼叫者保證 [offset, offset + size) 在裝置範圍內。
    virtual MemResult read(uint32_t offset, unsigned size, uint32_t& value) = 0;
    virtual MemResult write(uint32_t offset, unsigned size, uint32_t value) = 0;
};

}  // namespace bitexact
