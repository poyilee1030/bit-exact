// 測試用的假匯流排：稀疏記憶體 + 記下每一次存取 + 可以指定某些位址存取失敗。
//
// 它故意「笨」：只照小端序把位元組拼起來，不做符號延伸。
// 所以 LB／LH 讀到負數時，符號延伸一定是 Hart 自己做的。
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <vector>

#include "bitexact/bus.h"

struct Access {
    bool write;
    uint32_t addr;
    unsigned size;
    uint32_t value;
};

class FakeBus : public bitexact::Bus {
  public:
    bitexact::MemResult read(uint32_t addr, unsigned size, uint32_t& value) override {
        log.push_back({false, addr, size, 0});
        if (faults_any(addr, size)) return bitexact::MemResult::AccessFault;
        value = 0;
        for (unsigned k = 0; k < size; ++k) value |= uint32_t{peek(addr + k)} << (8 * k);
        log.back().value = value;
        return bitexact::MemResult::Ok;
    }
    bitexact::MemResult write(uint32_t addr, unsigned size, uint32_t value) override {
        log.push_back({true, addr, size, value});
        if (faults_any(addr, size)) return bitexact::MemResult::AccessFault;
        for (unsigned k = 0; k < size; ++k) mem[addr + k] = static_cast<uint8_t>(value >> (8 * k));
        return bitexact::MemResult::Ok;
    }

    uint8_t peek(uint32_t addr) const {
        auto it = mem.find(addr);
        return it == mem.end() ? 0 : it->second;
    }
    void poke32(uint32_t addr, uint32_t w) {
        for (unsigned k = 0; k < 4; ++k) mem[addr + k] = static_cast<uint8_t>(w >> (8 * k));
    }
    uint32_t peek32(uint32_t addr) const {
        uint32_t w = 0;
        for (unsigned k = 0; k < 4; ++k) w |= uint32_t{peek(addr + k)} << (8 * k);
        return w;
    }
    // 不含取指令的資料存取次數（取指令的位址都在 code_base 以上）。
    std::vector<Access> data_accesses(uint32_t code_base) const {
        std::vector<Access> out;
        for (const auto& a : log)
            if (a.addr < code_base) out.push_back(a);
        return out;
    }

    std::map<uint32_t, uint8_t> mem;
    std::set<uint32_t> faults;  // 這些位元組位址一碰就回報存取錯誤
    std::vector<Access> log;

  private:
    bool faults_any(uint32_t addr, unsigned size) const {
        for (unsigned k = 0; k < size; ++k)
            if (faults.count(addr + k)) return true;
        return false;
    }
};
