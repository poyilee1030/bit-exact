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
        std::printf("%08x  %-7.*s rd=%-2u rs1=%-2u rs2=%-2u imm=%-8d csr=0x%03x\n", word,
                    static_cast<int>(name.size()), name.data(), d.rd, d.rs1, d.rs2, d.imm, d.csr);
    }
    return 0;
}
