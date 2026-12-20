// 逐指令紀錄（trace）：每條「退休」的指令一行，格式和 Spike 的 --log-commits 相同，
// 讓 scripts/diff_trace.py 兩邊對照時只需要很少的正規化。
//
//   core   0: 3 0x80000050 (0x00000093) x1  0x00000000
//   core   0: 3 0x800001a8 (0x00112023) mem 0x80002000 0x00aa00aa
//   core   0: 3 0x800001ac (0x00012703) x14 0x00aa00aa mem 0x80002000
//   core   0: 3 0x800000dc (0x30529073) c773_mtvec 0x800000e4
//
// 「3」是特權等級（M）。發生例外的指令沒有退休，不印（Spike 也不印）。寫 x0 不印。
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace bitexact {

struct CsrWrite {
    uint16_t addr = 0;
    uint32_t value = 0;  // 寫完之後讀回來的值（WARL 合法化之後）
};

// 一條退休的指令改了什麼。由 Hart::step() 填寫。
struct Commit {
    uint32_t pc = 0;
    uint32_t insn = 0;
    uint8_t rd = 0;  // 0 = 沒有寫暫存器（寫 x0 也算沒有）
    uint32_t rd_value = 0;
    enum class Mem : uint8_t { None, Load, Store };
    Mem mem = Mem::None;
    uint32_t mem_addr = 0;
    uint32_t mem_value = 0;  // Store 才有意義
    uint8_t mem_size = 0;    // 1、2、4
    uint8_t csr_count = 0;
    std::array<CsrWrite, 2> csr{};
};

// CSR 在紀錄裡的名字（Spike 的寫法：c<十進位位址>_<名字>）。不認得的位址回傳 "unknown"。
const char* csr_name(uint16_t addr);

// 照 Spike 的格式排成一行（不含換行）。
std::string format_commit(const Commit& c);

}  // namespace bitexact
