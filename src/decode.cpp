// 指令解碼器的實作。對照：RISC-V 非特權規格第 2 章（RV32I）的格式圖與第 34 章的指令表。
//
// 做法：先看 opcode（bit 6:0）決定格式，再看 funct3（bit 14:12）、funct7（bit 31:25）決定是哪一條。
// 任何一層對不上就是非法指令。所有位元運算都用 uint32_t：無號數的移位與遮罩沒有未定義行為。
#include "bitexact/decode.h"

#include <array>
#include <cstddef>

namespace bitexact {
namespace {

// 取出 insn 的 [hi:lo] 位元（含兩端），右移到最低位。
constexpr uint32_t bits(uint32_t insn, unsigned hi, unsigned lo) {
    return (insn >> lo) & ((1u << (hi - lo + 1)) - 1u);
}

// 把最低 n 個位元當成 n 位元的二補數，符號延伸成 int32_t。
// 先左移把符號位元放到 bit 31，轉成 int32_t（C++20 起無號轉有號是取模，定義好的），
// 再算術右移回來（C++20 起有號數右移規定是算術右移）。
constexpr int32_t sign_extend(uint32_t value, unsigned n) {
    return static_cast<int32_t>(value << (32 - n)) >> (32 - n);
}

// 五種立即數的拼法，照規格圖 2.4。每一行註解寫「立即數的哪幾位 ← 指令字的哪幾位」。
constexpr int32_t imm_i(uint32_t insn) {
    return sign_extend(bits(insn, 31, 20), 12);  // imm[11:0] ← [31:20]
}
constexpr int32_t imm_s(uint32_t insn) {
    return sign_extend(bits(insn, 31, 25) << 5 |  // imm[11:5] ← [31:25]
                           bits(insn, 11, 7),     // imm[4:0]  ← [11:7]
                       12);
}
constexpr int32_t imm_b(uint32_t insn) {
    return sign_extend(bits(insn, 31, 31) << 12 |     // imm[12]   ← [31]
                           bits(insn, 7, 7) << 11 |   // imm[11]   ← [7]
                           bits(insn, 30, 25) << 5 |  // imm[10:5] ← [30:25]
                           bits(insn, 11, 8) << 1,    // imm[4:1]  ← [11:8]；imm[0] 永遠是 0
                       13);
}
constexpr int32_t imm_u(uint32_t insn) {
    return static_cast<int32_t>(insn & 0xFFFFF000u);  // imm[31:12] ← [31:12]，低 12 位補 0
}
constexpr int32_t imm_j(uint32_t insn) {
    return sign_extend(bits(insn, 31, 31) << 20 |      // imm[20]    ← [31]
                           bits(insn, 19, 12) << 12 |  // imm[19:12] ← [19:12]
                           bits(insn, 20, 20) << 11 |  // imm[11]    ← [20]
                           bits(insn, 30, 21) << 1,  // imm[10:1]  ← [30:21]；imm[0] 永遠是 0
                       21);
}

// opcode 的值（bit 6:0），名稱照規格的 opcode 表。
enum : uint32_t {
    kLoad = 0x03,
    kMiscMem = 0x0F,
    kOpImm = 0x13,
    kAuipc = 0x17,
    kStore = 0x23,
    kOp = 0x33,
    kLui = 0x37,
    kBranch = 0x63,
    kJalr = 0x67,
    kJal = 0x6F,
    kSystem = 0x73,
};

}  // namespace

Decoded decode(uint32_t insn) {
    Decoded d;
    const uint32_t opcode = bits(insn, 6, 0);
    const uint32_t funct3 = bits(insn, 14, 12);
    const uint32_t funct7 = bits(insn, 31, 25);
    const auto rd = static_cast<uint8_t>(bits(insn, 11, 7));
    const auto rs1 = static_cast<uint8_t>(bits(insn, 19, 15));
    const auto rs2 = static_cast<uint8_t>(bits(insn, 24, 20));
    const auto shamt = static_cast<int32_t>(rs2);  // 移位量和 rs2 在同一個欄位 [24:20]

    switch (opcode) {
        case kLui:
            d = {Op::LUI, rd, 0, 0, imm_u(insn), 0};
            break;
        case kAuipc:
            d = {Op::AUIPC, rd, 0, 0, imm_u(insn), 0};
            break;
        case kJal:
            d = {Op::JAL, rd, 0, 0, imm_j(insn), 0};
            break;
        case kJalr:
            if (funct3 == 0) d = {Op::JALR, rd, rs1, 0, imm_i(insn), 0};
            break;
        case kBranch: {
            // funct3：000 BEQ、001 BNE、100 BLT、101 BGE、110 BLTU、111 BGEU；010、011 保留。
            constexpr std::array<Op, 8> ops = {Op::BEQ, Op::BNE, Op::ILLEGAL, Op::ILLEGAL,
                                               Op::BLT, Op::BGE, Op::BLTU,    Op::BGEU};
            if (ops[funct3] != Op::ILLEGAL) d = {ops[funct3], 0, rs1, rs2, imm_b(insn), 0};
            break;
        }
        case kLoad: {
            // funct3：000 LB、001 LH、010 LW、100 LBU、101 LHU；011（RV64 的 LD）、110、111 保留。
            constexpr std::array<Op, 8> ops = {Op::LB,  Op::LH,  Op::LW,      Op::ILLEGAL,
                                               Op::LBU, Op::LHU, Op::ILLEGAL, Op::ILLEGAL};
            if (ops[funct3] != Op::ILLEGAL) d = {ops[funct3], rd, rs1, 0, imm_i(insn), 0};
            break;
        }
        case kStore: {
            // funct3：000 SB、001 SH、010 SW；其他保留。
            constexpr std::array<Op, 3> ops = {Op::SB, Op::SH, Op::SW};
            if (funct3 < ops.size()) d = {ops[funct3], 0, rs1, rs2, imm_s(insn), 0};
            break;
        }
        case kOpImm:
            switch (funct3) {
                case 0:
                    d = {Op::ADDI, rd, rs1, 0, imm_i(insn), 0};
                    break;
                case 2:
                    d = {Op::SLTI, rd, rs1, 0, imm_i(insn), 0};
                    break;
                case 3:
                    d = {Op::SLTIU, rd, rs1, 0, imm_i(insn), 0};
                    break;
                case 4:
                    d = {Op::XORI, rd, rs1, 0, imm_i(insn), 0};
                    break;
                case 6:
                    d = {Op::ORI, rd, rs1, 0, imm_i(insn), 0};
                    break;
                case 7:
                    d = {Op::ANDI, rd, rs1, 0, imm_i(insn), 0};
                    break;
                // 移位：imm[4:0] 是 shamt，imm[11:5] 是 funct7。RV32 的 shamt 只有 5 位元，
                // 所以 funct7 的最低位（也就是 RV64 的 shamt[5]）必須是 0，否則保留。
                case 1:
                    if (funct7 == 0x00) d = {Op::SLLI, rd, rs1, 0, shamt, 0};
                    break;
                case 5:
                    if (funct7 == 0x00) d = {Op::SRLI, rd, rs1, 0, shamt, 0};
                    if (funct7 == 0x20) d = {Op::SRAI, rd, rs1, 0, shamt, 0};
                    break;
                default:
                    break;
            }
            break;
        case kOp: {
            // funct7 = 0000000：ADD SLL SLT SLTU XOR SRL OR AND（依 funct3 0–7）
            // funct7 = 0100000：只有 SUB（funct3 0）與 SRA（funct3 5）
            // 其他 funct7（例如 0000001 是 M 擴充，Step 8 才做）一律非法。
            constexpr std::array<Op, 8> base = {Op::ADD, Op::SLL, Op::SLT, Op::SLTU,
                                                Op::XOR, Op::SRL, Op::OR,  Op::AND};
            Op op = Op::ILLEGAL;
            if (funct7 == 0x00) op = base[funct3];
            if (funct7 == 0x20 && funct3 == 0) op = Op::SUB;
            if (funct7 == 0x20 && funct3 == 5) op = Op::SRA;
            if (op != Op::ILLEGAL) d = {op, rd, rs1, rs2, 0, 0};
            break;
        }
        case kMiscMem:
            // FENCE 的 rd、rs1 保留給更細的 fence，規格要求實作忽略它們；
            // imm 欄位放 fm|pred|succ，原樣保留 12 個位元（不符號延伸）。
            if (funct3 == 0) {
                d = {Op::FENCE, 0, 0, 0, static_cast<int32_t>(bits(insn, 31, 20)), 0};
            }
            if (funct3 == 1) d = {Op::FENCE_I, 0, 0, 0, 0, 0};  // Zifencei；riscv-tests 會用到
            break;
        case kSystem: {
            const auto csr = static_cast<uint16_t>(bits(insn, 31, 20));
            const auto zimm = static_cast<int32_t>(rs1);  // CSR 立即數版本的 5 位元立即數（零延伸）
            switch (funct3) {
                case 0:
                    // ECALL 與 EBREAK 只差在 imm（0 與 1）；rd、rs1 必須是 0，其他值保留。
                    // 同一個 funct3 裡的 MRET、WFI 等特權指令到 Step 5、18 才支援，先當成非法。
                    if (rd == 0 && rs1 == 0 && csr == 0x000) d.op = Op::ECALL;
                    if (rd == 0 && rs1 == 0 && csr == 0x001) d.op = Op::EBREAK;
                    break;
                case 1:
                    d = {Op::CSRRW, rd, rs1, 0, 0, csr};
                    break;
                case 2:
                    d = {Op::CSRRS, rd, rs1, 0, 0, csr};
                    break;
                case 3:
                    d = {Op::CSRRC, rd, rs1, 0, 0, csr};
                    break;
                // 立即數版本：[19:15] 不是暫存器編號而是 5 位元的 zimm，放在 imm，rs1 留 0。
                // Step 5 判斷「要不要寫 CSR」時看 zimm 是不是 0（和暫存器版本看 rs1 是不是 x0 同一條規則）。
                case 5:
                    d = {Op::CSRRWI, rd, 0, 0, zimm, csr};
                    break;
                case 6:
                    d = {Op::CSRRSI, rd, 0, 0, zimm, csr};
                    break;
                case 7:
                    d = {Op::CSRRCI, rd, 0, 0, zimm, csr};
                    break;
                default:
                    break;  // funct3 = 100 保留
            }
            break;
        }
        default:
            break;  // 其他 opcode（含低 2 位不是 11 的壓縮指令）都不支援
    }
    return d;
}

std::string_view op_name(Op op) {
    // 順序必須和 enum class Op 一模一樣；static_assert 確認數目對得上。
    static constexpr std::array<std::string_view, 48> names = {
        "illegal", "lui",    "auipc", "jal",   "jalr",  "lb",     "lh",     "lw",
        "lbu",     "lhu",    "beq",   "bne",   "blt",   "bge",    "bltu",   "bgeu",
        "sb",      "sh",     "sw",    "addi",  "slti",  "sltiu",  "xori",   "ori",
        "andi",    "slli",   "srli",  "srai",  "add",   "sub",    "sll",    "slt",
        "sltu",    "xor",    "srl",   "sra",   "or",    "and",    "fence",  "fence.i",
        "ecall",   "ebreak", "csrrw", "csrrs", "csrrc", "csrrwi", "csrrsi", "csrrci",
    };
    static_assert(names.size() == static_cast<std::size_t>(Op::CSRRCI) + 1,
                  "名稱表和 Op 的數目不同");
    return names[static_cast<std::size_t>(op)];
}

}  // namespace bitexact
