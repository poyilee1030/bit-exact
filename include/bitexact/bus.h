// 匯流排：Hart（initiator）經由它讀寫裝置（target）。
//
// Bus 是抽象介面：Hart 只認識它，不知道後面接了什麼。單元測試可以換成一個記錄所有存取的假匯流排；
// 真正的模擬器用 SystemBus，照「位址範圍 → 裝置」的表做位址解碼。
#pragma once

#include <cstdint>
#include <vector>

#include "bitexact/device.h"

namespace bitexact {

class Bus {
  public:
    virtual ~Bus() = default;
    // addr 是完整的 32 位元位址；size 是 1、2 或 4。對齊與否由呼叫者（Hart）先檢查。
    virtual MemResult read(uint32_t addr, unsigned size, uint32_t& value) = 0;
    virtual MemResult write(uint32_t addr, unsigned size, uint32_t value) = 0;
    // 取指令。內容就是讀 4 個位元組；分開是為了讓模擬匯流排時間的平台分得出來（tlm/bus_port.h，Step 42）。
    virtual MemResult fetch(uint32_t addr, uint32_t& insn) { return read(addr, 4, insn); }
};

class SystemBus : public Bus {
  public:
    // 把裝置放在 [base, base + dev.size())。和已經放好的範圍重疊、或超出 32 位元位址空間時
    // 丟 std::invalid_argument（這是組裝模擬器時的程式錯誤，不是模擬中會發生的事）。
    // SystemBus 不擁有裝置：裝置要活得比匯流排久。
    void map(uint32_t base, Device& dev);

    MemResult read(uint32_t addr, unsigned size, uint32_t& value) override;
    MemResult write(uint32_t addr, unsigned size, uint32_t value) override;

  private:
    struct Region {
        uint32_t base;
        uint32_t size;
        Device* dev;
    };
    // 找到完整包住 [addr, addr + size) 的區域；找不到回傳 nullptr。
    Region* find(uint32_t addr, unsigned size);
    std::vector<Region> regions_;
};

}  // namespace bitexact
