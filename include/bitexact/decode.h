// 指令解碼器：把 32 位元的指令字拆成「哪一條指令、哪些暫存器、立即數」。
//
// 純函式：不讀寫任何狀態，同一個指令字永遠得到同一個結果，所以可以單獨測試。
// 依據：RISC-V 非特權規格（Unprivileged ISA）第 2 章 RV32I、Zicsr、Zifencei 的編碼表。
#pragma once

#include <cstdint>
#include <string_view>

namespace bitexact {

// 支援的指令。enum class（C++11）和舊式 enum 的差別：名字不會漏到外面的命名空間
// （要寫 Op::ADD），也不會自動轉成 int。
enum class Op : uint8_t {
    ILLEGAL,  // 不認得、保留的編碼，或這個模擬器不支援的擴充
    // U、J 格式
    LUI,
    AUIPC,
    JAL,
    // I 格式：跳躍與載入
    JALR,
    LB,
    LH,
    LW,
    LBU,
    LHU,
    // B 格式：條件分支
    BEQ,
    BNE,
    BLT,
    BGE,
    BLTU,
    BGEU,
    // S 格式：儲存
    SB,
    SH,
    SW,
    // I 格式：立即數運算與移位
    ADDI,
    SLTI,
    SLTIU,
    XORI,
    ORI,
    ANDI,
    SLLI,
    SRLI,
    SRAI,
    // R 格式：暫存器運算
    ADD,
    SUB,
    SLL,
    SLT,
    SLTU,
    XOR,
    SRL,
    SRA,
    OR,
    AND,
    // 記憶體順序與系統
    FENCE,
    FENCE_I,
    ECALL,
    EBREAK,
    MRET,  // 特權規格：從 M-mode 的 trap 返回（Step 5）
    WFI,   // 特權規格：等中斷（Step 18）：沒有「致能而且待決」的中斷就停住（Step 35，hart.cpp）
    // Zicsr
    CSRRW,
    CSRRS,
    CSRRC,
    CSRRWI,
    CSRRSI,
    CSRRCI,
    // M 擴充（乘除法，Step 8）：R 格式，opcode OP、funct7 = 0000001，funct3 選哪一條
    MUL,
    MULH,
    MULHSU,
    MULHU,
    DIV,
    DIVU,
    REM,
    REMU,
};

// 解碼結果。沒有用到的欄位是 0。
struct Decoded {
    Op op = Op::ILLEGAL;
    uint8_t rd = 0;  // 目的暫存器 0–31（寫入 x0 要被丟掉，那是執行階段的事）
    uint8_t rs1 = 0;  // 來源暫存器 1（CSR 的立即數版本沒有 rs1，那 5 個位元是 zimm，放在 imm）
    uint8_t rs2 = 0;  // 來源暫存器 2
    int32_t imm = 0;  // 已經符號延伸的立即數；LUI／AUIPC 是已左移 12 位的值；
        // 移位指令是 shamt；CSR 立即數版本是 5 位元的 zimm（不延伸）；
        // FENCE 是 fm|pred|succ 的 12 個位元
    uint16_t csr = 0;  // CSR 位址（12 位元）
};

// 解碼一個指令字。不認得的編碼回傳 op == Op::ILLEGAL，其他欄位為 0。
Decoded decode(uint32_t insn);

// 指令的組語名稱（小寫，和 objdump 一樣，例如 "fence.i"）。ILLEGAL 回傳 "illegal"。
std::string_view op_name(Op op);

}  // namespace bitexact
