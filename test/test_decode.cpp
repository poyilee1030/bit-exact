// 解碼器的單元測試。
//
// 兩種標準答案，都不是從我們自己的解碼器來的：
//   1. 組譯器：test/vectors/decode.txt 由 scripts/gen_decode_vectors.py 用 GNU as／objdump 產生。
//   2. 規格的位元圖：立即數邊界與非法編碼的測試，指令字照非特權規格第 2 章的格式圖逐位元手拼。
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "bitexact/decode.h"

using bitexact::decode;
using bitexact::Decoded;
using bitexact::Op;
using bitexact::op_name;

namespace {

// ---- 1. 組譯器產生的向量表 ----------------------------------------------

// 每一筆：行號、指令字、助憶符、列出的欄位。
struct Vector {
    int line = 0;
    uint32_t word = 0;
    std::string mnemonic;
    std::map<std::string, long> fields;
};

std::vector<Vector> load_vectors() {
    std::vector<Vector> out;
    std::ifstream in(BITEXACT_VECTOR_DIR "/decode.txt");
    std::string text;
    int line_no = 0;
    while (std::getline(in, text)) {
        ++line_no;
        if (text.empty() || text[0] == '#') continue;
        std::istringstream ss(text);
        Vector v;
        v.line = line_no;
        std::string word;
        ss >> word >> v.mnemonic;
        v.word = static_cast<uint32_t>(std::stoul(word, nullptr, 16));
        std::string kv;
        while (ss >> kv) {
            auto eq = kv.find('=');
            v.fields[kv.substr(0, eq)] = std::stol(kv.substr(eq + 1));
        }
        out.push_back(v);
    }
    return out;
}

// 解碼結果的某個欄位；名稱和向量表一樣。
long field(const Decoded& d, const std::string& name) {
    if (name == "rd") return d.rd;
    if (name == "rs1") return d.rs1;
    if (name == "rs2") return d.rs2;
    if (name == "imm") return d.imm;
    if (name == "csr") return d.csr;
    ADD_FAILURE() << "向量表裡有不認得的欄位：" << name;
    return 0;
}

TEST(DecodeVectors, TableIsNotEmpty) {
    // 向量檔讀不到時，下面的測試會「0 筆全過」；先確定真的讀到了。
    EXPECT_GE(load_vectors().size(), 400u);
}

TEST(DecodeVectors, EveryVectorDecodesLikeTheAssembler) {
    int bad = 0;
    for (const auto& v : load_vectors()) {
        Decoded d = decode(v.word);
        std::ostringstream where;
        where << "decode.txt 第 " << v.line << " 行（" << std::hex << v.word << std::dec << " "
              << v.mnemonic << "）";
        if (op_name(d.op) != v.mnemonic) {
            ADD_FAILURE() << where.str() << "：指令是 " << op_name(d.op);
            ++bad;
            continue;
        }
        // 列出的欄位要相等；沒列出的欄位（對這種格式沒有意義）要是 0。
        for (const char* name : {"rd", "rs1", "rs2", "imm", "csr"}) {
            auto it = v.fields.find(name);
            long want = it == v.fields.end() ? 0 : it->second;
            long got = field(d, name);
            if (got != want) {
                ADD_FAILURE() << where.str() << "：" << name << " 期待 " << want << "，得到 "
                              << got;
                ++bad;
            }
        }
        if (bad > 20) break;  // 第一個分歧點最重要；全部印出來反而看不到它
    }
}

TEST(DecodeVectors, EveryOpIsCovered) {
    std::set<std::string> seen;
    for (const auto& v : load_vectors()) seen.insert(v.mnemonic);
    for (int i = static_cast<int>(Op::LUI); i <= static_cast<int>(Op::REMU); ++i) {
        auto op = static_cast<Op>(i);
        EXPECT_TRUE(seen.count(std::string(op_name(op)))) << op_name(op) << " 沒有任何向量";
    }
}

// ---- 2. 照規格的位元圖手拼 ------------------------------------------------
// 格式圖（非特權規格圖 2.4）：
//   R: funct7[31:25] rs2[24:20] rs1[19:15] funct3[14:12] rd[11:7] opcode[6:0]
//   I: imm[11:0]=[31:20]
//   S: imm[11:5]=[31:25]  imm[4:0]=[11:7]
//   B: imm[12]=[31] imm[10:5]=[30:25] imm[4:1]=[11:8] imm[11]=[7]
//   U: imm[31:12]=[31:12]
//   J: imm[20]=[31] imm[10:1]=[30:21] imm[11]=[20] imm[19:12]=[19:12]

constexpr uint32_t OP_IMM = 0x13, STORE = 0x23, BRANCH = 0x63, JAL_OP = 0x6F, LUI_OP = 0x37,
                   OP = 0x33;

TEST(DecodeImmediate, IFormatSignExtends) {
    // addi x1, x2, imm：imm 欄位 0x800 是 -2048，0x7FF 是 2047，0xFFF 是 -1。
    EXPECT_EQ(decode(0x800u << 20 | 2u << 15 | 1u << 7 | OP_IMM).imm, -2048);
    EXPECT_EQ(decode(0x7FFu << 20 | 2u << 15 | 1u << 7 | OP_IMM).imm, 2047);
    EXPECT_EQ(decode(0xFFFu << 20 | 2u << 15 | 1u << 7 | OP_IMM).imm, -1);
}

TEST(DecodeImmediate, SFormatJoinsTwoPieces) {
    // sw x3, imm(x4)：imm[11:5] 在 [31:25]、imm[4:0] 在 [11:7]。
    auto sw = [](uint32_t hi7, uint32_t lo5) {
        return hi7 << 25 | 3u << 20 | 4u << 15 | 2u << 12 | lo5 << 7 | STORE;
    };
    EXPECT_EQ(decode(sw(0x00, 0x1F)).imm, 31);
    EXPECT_EQ(decode(sw(0x01, 0x00)).imm, 32);
    EXPECT_EQ(decode(sw(0x40, 0x00)).imm, -2048);
    EXPECT_EQ(decode(sw(0x7F, 0x1F)).imm, -1);
}

TEST(DecodeImmediate, BFormatEachBitAlone) {
    // beq x0, x0：每一個立即數位元單獨為 1，對到指令字的哪一個位元（照格式圖）。
    struct Case {
        uint32_t insn_bit;
        int32_t imm;
    };
    const std::array<Case, 12> cases = {{
        {8, 2},
        {9, 4},
        {10, 8},
        {11, 16},  // imm[4:1]
        {25, 32},
        {26, 64},
        {27, 128},
        {28, 256},
        {29, 512},
        {30, 1024},   // imm[10:5]
        {7, 2048},    // imm[11]
        {31, -4096},  // imm[12]：符號位元
    }};
    for (const auto& c : cases) {
        Decoded d = decode(1u << c.insn_bit | BRANCH);
        EXPECT_EQ(d.op, Op::BEQ) << "bit " << c.insn_bit;
        EXPECT_EQ(d.imm, c.imm) << "指令字的 bit " << c.insn_bit;
    }
}

TEST(DecodeImmediate, JFormatEachBitAlone) {
    // jal x0：照格式圖，指令字的 bit b 單獨為 1 時，立即數應該是哪個值。
    //   [30:21] → imm[10:1]、[20] → imm[11]、[19:12] → imm[19:12]、[31] → imm[20]（符號位元）
    auto want = [](unsigned b) -> int32_t {
        if (b >= 21 && b <= 30) return 1 << (b - 20);
        if (b == 20) return 1 << 11;
        if (b >= 12 && b <= 19) return 1 << b;
        return -(1 << 20);  // b == 31
    };
    for (unsigned b = 12; b <= 31; ++b) {
        Decoded d = decode(1u << b | JAL_OP);
        EXPECT_EQ(d.op, Op::JAL);
        EXPECT_EQ(d.imm, want(b)) << "指令字的 bit " << b;
    }
    // 全部為 1：-2（最小的負偏移）
    EXPECT_EQ(decode(0xFFFFF000u | JAL_OP).imm, -2);
}

TEST(DecodeImmediate, IAndSFormatEachBitAlone) {
    // I：[31:20] → imm[11:0]；S：[31:25] → imm[11:5]、[11:7] → imm[4:0]。bit 31 是符號位元 -2048。
    for (unsigned k = 0; k <= 11; ++k) {
        const int32_t want = k == 11 ? -2048 : 1 << k;
        EXPECT_EQ(decode(1u << (20 + k) | OP_IMM).imm, want) << "I 格式 imm[" << k << "]";
        const uint32_t s_bit = k <= 4 ? 7 + k : 25 + (k - 5);
        EXPECT_EQ(decode(1u << s_bit | 2u << 12 | STORE).imm, want) << "S 格式 imm[" << k << "]";
    }
}

TEST(DecodeImmediate, UFormatEachBitAlone) {
    // U：[31:12] → imm[31:12]，低 12 位補 0。
    for (unsigned b = 12; b <= 31; ++b) {
        EXPECT_EQ(decode(1u << b | LUI_OP).imm, static_cast<int32_t>(1u << b)) << "bit " << b;
    }
}

TEST(DecodeImmediate, UFormatKeepsUpperBits) {
    EXPECT_EQ(decode(0x80000000u | 5u << 7 | LUI_OP).imm, INT32_MIN);
    EXPECT_EQ(decode(0x12345000u | 5u << 7 | LUI_OP).imm, 0x12345000);
}

TEST(DecodeRegisters, X0AsDestinationStillDecodes) {
    // addi x0, x0, 0（nop）：寫入 x0 要被丟掉，但那是執行階段的事；解碼照樣是 ADDI、rd = 0。
    Decoded d = decode(0x00000013);
    EXPECT_EQ(d.op, Op::ADDI);
    EXPECT_EQ(d.rd, 0);
}

TEST(DecodeRegisters, FieldsAtBothEnds) {
    // add x31, x31, x31：每個暫存器欄位都是 5 個 1。
    Decoded d = decode(0u << 25 | 31u << 20 | 31u << 15 | 0u << 12 | 31u << 7 | OP);
    EXPECT_EQ(d.op, Op::ADD);
    EXPECT_EQ(d.rd, 31);
    EXPECT_EQ(d.rs1, 31);
    EXPECT_EQ(d.rs2, 31);
}

// ---- 3. 非法編碼 -------------------------------------------------------------

TEST(DecodeIllegal, ReservedEncodings) {
    struct Case {
        uint32_t insn;
        const char* why;
    };
    const std::array<Case, 14> cases = {{
        {0x00000000, "全 0：規格定義為非法"},
        {0xFFFFFFFF, "全 1：opcode 1111111 保留"},
        {0x00000001, "低 2 位元不是 11：壓縮指令（不支援 C）"},
        {0x04000033, "OP 的 funct7 = 0000010：保留（0000001 是 M 擴充）"},
        {0x40004033, "OP 的 funct3 = XOR 配 funct7 = 0100000：保留"},
        {0x40001013, "SLLI 的 funct7 = 0100000：保留"},
        {0x02005013, "SRLI 的 imm[11:5] = 0000001：RV32 的 shamt[5] 必須是 0"},
        {0x00003003, "LOAD 的 funct3 = 011：RV64 的 LD"},
        {0x00007003, "LOAD 的 funct3 = 111：保留"},
        {0x00003023, "STORE 的 funct3 = 011：RV64 的 SD"},
        {0x00002063, "BRANCH 的 funct3 = 010：保留"},
        {0x00001067, "JALR 的 funct3 = 001：保留"},
        {0x00004073, "SYSTEM 的 funct3 = 100：保留"},
    }};
    for (const auto& c : cases) {
        Decoded d = decode(c.insn);
        EXPECT_EQ(d.op, Op::ILLEGAL)
            << std::hex << c.insn << "：" << c.why << "，卻解成 " << op_name(d.op);
        EXPECT_EQ(d.rd, 0);
        EXPECT_EQ(d.imm, 0);
    }
}

TEST(DecodeIllegal, EcallWithNonZeroFieldsIsReserved) {
    // ECALL／EBREAK 的 rd 與 rs1 欄位必須是 0；其他值保留。
    EXPECT_EQ(decode(0x00000073).op, Op::ECALL);
    EXPECT_EQ(decode(0x00100073).op, Op::EBREAK);
    EXPECT_EQ(decode(0x000000F3).op, Op::ILLEGAL);  // rd = 1
    EXPECT_EQ(decode(0x00008073).op, Op::ILLEGAL);  // rs1 = 1
}

TEST(DecodeSystem, MretAndItsReservedNeighbours) {
    // MRET（特權規格）：0011000 00010 00000 000 00000 1110011。rd、rs1 也必須是 0。
    EXPECT_EQ(decode(0x30200073).op, Op::MRET);
    EXPECT_EQ(decode(0x302000F3).op, Op::ILLEGAL);  // rd = 1
    EXPECT_EQ(decode(0x30208073).op, Op::ILLEGAL);  // rs1 = 1
    EXPECT_EQ(decode(0x10200073).op, Op::ILLEGAL);  // SRET：沒有 S-mode
    EXPECT_EQ(op_name(Op::MRET), "mret");
}

TEST(DecodeSystem, WfiAndItsReservedNeighbours) {
    // WFI（特權規格）：0001000 00101 00000 000 00000 1110011。rd、rs1 也必須是 0。
    EXPECT_EQ(decode(0x10500073).op, Op::WFI);
    EXPECT_EQ(decode(0x105000F3).op, Op::ILLEGAL);  // rd = 1
    EXPECT_EQ(decode(0x10508073).op, Op::ILLEGAL);  // rs1 = 1
    EXPECT_EQ(op_name(Op::WFI), "wfi");
}

TEST(DecodeName, IllegalHasAName) {
    EXPECT_EQ(op_name(Op::ILLEGAL), "illegal");
}

}  // namespace
