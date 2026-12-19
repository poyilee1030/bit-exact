// docs/examples/step04/run_sum.cpp — 第四章用：把組譯好的程式載進 RAM，讓 Hart 一步一步跑，印出每一步。
//
// 用法：run_sum 程式.bin
// 和 test_hart.cpp 的驗收測試一樣：PC 走到最後一個字（`j .`）就停。
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

#include "bitexact/bus.h"
#include "bitexact/decode.h"
#include "bitexact/hart.h"
#include "bitexact/ram.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "用法：run_sum 程式.bin\n");
        return 2;
    }
    std::ifstream f(argv[1], std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "打不開 %s\n", argv[1]);
        return 2;
    }
    const std::vector<uint8_t> image{std::istreambuf_iterator<char>(f),
                                     std::istreambuf_iterator<char>()};

    // 組裝一台最小的機器：64 KiB RAM 放在 0x80000000，Hart 從那裡開始。
    bitexact::Ram ram(64 * 1024);
    if (image.size() < 4 || image.size() > ram.size()) {
        std::fprintf(stderr, "%s 有 %zu 位元組：要至少 4、最多 %u\n", argv[1], image.size(),
                     ram.size());
        return 2;
    }
    ram.load(0, image);
    bitexact::SystemBus bus;
    bus.map(0x80000000u, ram);
    bitexact::Hart hart(bus);

    const char* abi[32] = {"zero", "ra", "sp", "gp", "tp",  "t0",  "t1", "t2", "s0", "s1", "a0",
                           "a1",   "a2", "a3", "a4", "a5",  "a6",  "a7", "s2", "s3", "s4", "s5",
                           "s6",   "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
    const uint32_t done = 0x80000000u + static_cast<uint32_t>(image.size()) - 4;

    std::printf("step  pc          指令字      op    結果\n");
    int step = 0;
    while (hart.pc() != done && step < 1000) {
        uint32_t insn = 0;
        bus.read(hart.pc(), 4, insn);  // 只為了印出來；Hart 自己也會再取一次
        const uint32_t pc = hart.pc();
        const bitexact::Decoded d = bitexact::decode(insn);
        const bitexact::StepResult r = hart.step();
        ++step;
        if (r.trapped) {
            std::printf("例外：cause %u，tval 0x%08x\n", r.cause, r.tval);
            return 1;
        }
        const auto name = bitexact::op_name(d.op);
        // 頭 6 步（初始化 + 第 1 圈）和最後 3 步（第 10 圈）印出來，中間省略。
        if (step <= 6 || step > 30) {
            std::printf("%4d  0x%08x  0x%08x  %-5.*s ", step, pc, insn,
                        static_cast<int>(name.size()), name.data());
            if (d.op == bitexact::Op::BNE) {
                std::printf("%s → pc = 0x%08x\n", hart.pc() == pc + 4 ? "不跳" : "跳回", hart.pc());
            } else {
                std::printf("%s = %u\n", abi[d.rd], hart.reg(d.rd));
            }
        } else if (step == 7) {
            std::printf("  ⋮   （第 2 到第 9 圈，省略）\n");
        }
    }
    std::printf("停在 0x%08x，共 %d 步；a0 = %u\n", hart.pc(), step, hart.reg(10));
    return 0;
}
