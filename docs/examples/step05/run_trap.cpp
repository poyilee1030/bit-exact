// docs/examples/step05/run_trap.cpp — 第五章用：跑 test/asm/trap_mcause.S，印出每一步，
// 遇到 trap 時印出硬體存下的 mepc、mcause、mtval，最後印出 tohost 的結果。
//
// 用法：run_trap 程式.bin
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

#include "bitexact/bus.h"
#include "bitexact/csr.h"
#include "bitexact/decode.h"
#include "bitexact/hart.h"
#include "bitexact/ram.h"
#include "bitexact/tohost.h"

namespace {
uint32_t csr(const bitexact::Hart& h, uint16_t addr) {
    uint32_t v = 0;
    h.csrs().read(addr, v);
    return v;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "用法：run_trap 程式.bin\n");
        return 2;
    }
    std::ifstream f(argv[1], std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "打不開 %s\n", argv[1]);
        return 2;
    }
    const std::vector<uint8_t> image{std::istreambuf_iterator<char>(f),
                                     std::istreambuf_iterator<char>()};

    // RAM 放在 0x80000000（4 KiB），tohost 緊接在後面的 0x80001000。
    bitexact::Ram ram(0x1000);
    if (image.empty() || image.size() > ram.size()) {
        std::fprintf(stderr, "%s 的大小不對：%zu 位元組\n", argv[1], image.size());
        return 2;
    }
    ram.load(0, image);
    bitexact::ToHost tohost;
    bitexact::SystemBus bus;
    bus.map(0x80000000u, ram);
    bus.map(0x80001000u, tohost);
    bitexact::Hart hart(bus);

    for (int step = 1; step <= 100 && !tohost.done(); ++step) {
        const uint32_t pc = hart.pc();
        uint32_t insn = 0;
        bus.read(pc, 4, insn);
        const auto name = bitexact::op_name(bitexact::decode(insn).op);
        const bitexact::StepResult r = hart.step();
        std::printf("%3d  0x%08x  0x%08x  %-8.*s", step, pc, insn, static_cast<int>(name.size()),
                    name.data());
        if (r.trapped) {
            std::printf("trap → mepc=0x%08x mcause=%u mtval=0x%08x，跳到 0x%08x\n",
                        csr(hart, bitexact::csr::kMepc), csr(hart, bitexact::csr::kMcause),
                        csr(hart, bitexact::csr::kMtval), hart.pc());
        } else {
            std::printf("\n");
        }
    }
    switch (tohost.state()) {
        case bitexact::ToHost::State::Passed: std::printf("tohost：通過\n"); break;
        case bitexact::ToHost::State::Failed:
            std::printf("tohost：寫入 %u → 失敗於第 %u 項\n", tohost.value(), tohost.test_number());
            break;
        case bitexact::ToHost::State::Unsupported: std::printf("tohost：不支援的值\n"); break;
        case bitexact::ToHost::State::Running: std::printf("100 步內沒有寫 tohost\n"); return 1;
    }
    return 0;
}
