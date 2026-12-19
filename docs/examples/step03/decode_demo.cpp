// docs/examples/step03/decode_demo.cpp — 第三章用：把命令列給的指令字交給 decode()，印出每個欄位。
//
// 用法：decode_demo 0x00a58593 0xfe512e23 ...
#include <cstdio>
#include <cstdlib>

#include "bitexact/decode.h"

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        auto word = static_cast<uint32_t>(std::strtoul(argv[i], nullptr, 0));
        bitexact::Decoded d = bitexact::decode(word);
        std::string_view name = bitexact::op_name(d.op);
        // uint8_t、uint16_t 傳進 printf 會先提升成 int；%u、%x 要的是 unsigned，所以明寫轉型。
        std::printf("%08x  %-7.*s rd=%-2u rs1=%-2u rs2=%-2u imm=%-8d csr=0x%03x\n", word,
                    static_cast<int>(name.size()), name.data(), static_cast<unsigned>(d.rd),
                    static_cast<unsigned>(d.rs1), static_cast<unsigned>(d.rs2), d.imm,
                    static_cast<unsigned>(d.csr));
    }
    return 0;
}
