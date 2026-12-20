#include "bitexact/trace.h"

#include <algorithm>
#include <cstdio>

#include "bitexact/csr.h"

namespace bitexact {

const char* csr_name(uint16_t addr) {
    // pmpcfg0–3、pmpaddr0–15：名字後面的數字照位址算。
    static constexpr const char* kPmpcfg[] = {"pmpcfg0", "pmpcfg1", "pmpcfg2", "pmpcfg3"};
    static constexpr const char* kPmpaddr[] = {"pmpaddr0",  "pmpaddr1",  "pmpaddr2",  "pmpaddr3",
                                               "pmpaddr4",  "pmpaddr5",  "pmpaddr6",  "pmpaddr7",
                                               "pmpaddr8",  "pmpaddr9",  "pmpaddr10", "pmpaddr11",
                                               "pmpaddr12", "pmpaddr13", "pmpaddr14", "pmpaddr15"};
    if (addr >= csr::kPmpcfg0 && addr < csr::kPmpcfg0 + 4) return kPmpcfg[addr - csr::kPmpcfg0];
    if (addr >= csr::kPmpaddr0 && addr < csr::kPmpaddr0 + 16)
        return kPmpaddr[addr - csr::kPmpaddr0];
    switch (addr) {
        case csr::kMstatus: return "mstatus";
        case csr::kMstatush: return "mstatush";
        case csr::kMcountinhibit: return "mcountinhibit";
        case csr::kMisa: return "misa";
        case csr::kMie: return "mie";
        case csr::kMip: return "mip";
        case csr::kMtvec: return "mtvec";
        case csr::kMscratch: return "mscratch";
        case csr::kMepc: return "mepc";
        case csr::kMcause: return "mcause";
        case csr::kMtval: return "mtval";
        case csr::kMcycle: return "mcycle";
        case csr::kMinstret: return "minstret";
        case csr::kMcycleh: return "mcycleh";
        case csr::kMinstreth: return "minstreth";
        case csr::kTselect: return "tselect";
        case csr::kTdata1: return "tdata1";
        case csr::kTdata2: return "tdata2";
        default: return "unknown";
    }
}

std::string format_commit(const Commit& c) {
    std::string line;
    // 每一段都很短（最長的是一個 CSR：約 40 字元），先印進小緩衝區再接到 line 後面；
    // snprintf 會截斷而不會寫出界，萬一被截斷也只是那一段少字。
    auto add = [&line](const char* fmt, auto... args) {
        char part[64];
        const int n = std::snprintf(part, sizeof part, fmt, args...);
        if (n > 0) line.append(part, std::min(static_cast<size_t>(n), sizeof part - 1));
    };
    add("core   0: 3 0x%08x (0x%08x)", c.pc, c.insn);
    // 順序照 Spike：暫存器、CSR、記憶體。x 後面的編號佔 2 格（"x5  0x…"、"x10 0x…"）。
    if (c.rd != 0) add(" x%-2u 0x%08x", unsigned{c.rd}, c.rd_value);
    for (unsigned i = 0; i < c.csr_count; ++i)
        add(" c%u_%s 0x%08x", unsigned{c.csr[i].addr}, csr_name(c.csr[i].addr), c.csr[i].value);
    if (c.mem == Commit::Mem::Load) add(" mem 0x%08x", c.mem_addr);
    // 寫入的值照寬度印：1 位元組 2 位數、2 位元組 4 位數、4 位元組 8 位數。
    if (c.mem == Commit::Mem::Store)
        add(" mem 0x%08x 0x%0*x", c.mem_addr, int{c.mem_size} * 2, c.mem_value);
    return line;
}

}  // namespace bitexact
