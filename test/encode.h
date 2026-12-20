// 測試用的指令編碼器：照非特權規格圖 2.4 的格式圖，把欄位拼成 32 位元的指令字。
//
// 只給測試用，和 src/decode.cpp 分開寫（方向相反：這裡是「欄位 → 指令字」），
// 所以 Hart 的測試不必依賴解碼器的實作就能造出任意指令。
#pragma once

#include <cstdint>

namespace enc {

constexpr uint32_t r(uint32_t f7, uint32_t rs2, uint32_t rs1, uint32_t f3, uint32_t rd,
                     uint32_t op) {
    return f7 << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | rd << 7 | op;
}
constexpr uint32_t i(int32_t imm, uint32_t rs1, uint32_t f3, uint32_t rd, uint32_t op) {
    return (static_cast<uint32_t>(imm) & 0xFFF) << 20 | rs1 << 15 | f3 << 12 | rd << 7 | op;
}
constexpr uint32_t s(int32_t imm, uint32_t rs2, uint32_t rs1, uint32_t f3, uint32_t op) {
    const auto u = static_cast<uint32_t>(imm);
    return (u >> 5 & 0x7F) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | (u & 0x1F) << 7 | op;
}
constexpr uint32_t b(int32_t imm, uint32_t rs2, uint32_t rs1, uint32_t f3) {
    const auto u = static_cast<uint32_t>(imm);
    return (u >> 12 & 1) << 31 | (u >> 5 & 0x3F) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 |
           (u >> 1 & 0xF) << 8 | (u >> 11 & 1) << 7 | 0x63;
}
constexpr uint32_t u(uint32_t imm20, uint32_t rd, uint32_t op) {
    return imm20 << 12 | rd << 7 | op;
}
constexpr uint32_t j(int32_t imm, uint32_t rd) {
    const auto v = static_cast<uint32_t>(imm);
    return (v >> 20 & 1) << 31 | (v >> 1 & 0x3FF) << 21 | (v >> 11 & 1) << 20 |
           (v >> 12 & 0xFF) << 12 | rd << 7 | 0x6F;
}

// 常用指令（名稱照組語）。
constexpr uint32_t add(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x00, b_, a, 0, rd, 0x33);
}
constexpr uint32_t sub(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x20, b_, a, 0, rd, 0x33);
}
constexpr uint32_t sll(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x00, b_, a, 1, rd, 0x33);
}
constexpr uint32_t slt(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x00, b_, a, 2, rd, 0x33);
}
constexpr uint32_t sltu(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x00, b_, a, 3, rd, 0x33);
}
constexpr uint32_t xor_(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x00, b_, a, 4, rd, 0x33);
}
constexpr uint32_t srl(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x00, b_, a, 5, rd, 0x33);
}
constexpr uint32_t sra(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x20, b_, a, 5, rd, 0x33);
}
constexpr uint32_t or_(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x00, b_, a, 6, rd, 0x33);
}
constexpr uint32_t and_(uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x00, b_, a, 7, rd, 0x33);
}
constexpr uint32_t addi(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 0, rd, 0x13);
}
constexpr uint32_t slti(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 2, rd, 0x13);
}
constexpr uint32_t sltiu(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 3, rd, 0x13);
}
constexpr uint32_t xori(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 4, rd, 0x13);
}
constexpr uint32_t ori(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 6, rd, 0x13);
}
constexpr uint32_t andi(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 7, rd, 0x13);
}
constexpr uint32_t slli(uint32_t rd, uint32_t a, uint32_t sh) {
    return r(0x00, sh, a, 1, rd, 0x13);
}
constexpr uint32_t srli(uint32_t rd, uint32_t a, uint32_t sh) {
    return r(0x00, sh, a, 5, rd, 0x13);
}
constexpr uint32_t srai(uint32_t rd, uint32_t a, uint32_t sh) {
    return r(0x20, sh, a, 5, rd, 0x13);
}
constexpr uint32_t lb(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 0, rd, 0x03);
}
constexpr uint32_t lh(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 1, rd, 0x03);
}
constexpr uint32_t lw(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 2, rd, 0x03);
}
constexpr uint32_t lbu(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 4, rd, 0x03);
}
constexpr uint32_t lhu(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 5, rd, 0x03);
}
constexpr uint32_t sb(uint32_t src, uint32_t a, int32_t imm) {
    return s(imm, src, a, 0, 0x23);
}
constexpr uint32_t sh(uint32_t src, uint32_t a, int32_t imm) {
    return s(imm, src, a, 1, 0x23);
}
constexpr uint32_t sw(uint32_t src, uint32_t a, int32_t imm) {
    return s(imm, src, a, 2, 0x23);
}
constexpr uint32_t beq(uint32_t a, uint32_t b_, int32_t off) {
    return b(off, b_, a, 0);
}
constexpr uint32_t bne(uint32_t a, uint32_t b_, int32_t off) {
    return b(off, b_, a, 1);
}
constexpr uint32_t blt(uint32_t a, uint32_t b_, int32_t off) {
    return b(off, b_, a, 4);
}
constexpr uint32_t bge(uint32_t a, uint32_t b_, int32_t off) {
    return b(off, b_, a, 5);
}
constexpr uint32_t bltu(uint32_t a, uint32_t b_, int32_t off) {
    return b(off, b_, a, 6);
}
constexpr uint32_t bgeu(uint32_t a, uint32_t b_, int32_t off) {
    return b(off, b_, a, 7);
}
constexpr uint32_t jal(uint32_t rd, int32_t off) {
    return j(off, rd);
}
constexpr uint32_t jalr(uint32_t rd, uint32_t a, int32_t imm) {
    return i(imm, a, 0, rd, 0x67);
}
constexpr uint32_t lui(uint32_t rd, uint32_t imm20) {
    return u(imm20, rd, 0x37);
}
constexpr uint32_t auipc(uint32_t rd, uint32_t imm20) {
    return u(imm20, rd, 0x17);
}
constexpr uint32_t ecall() {
    return 0x00000073;
}
constexpr uint32_t ebreak() {
    return 0x00100073;
}
constexpr uint32_t fence() {
    return 0x0FF0000F;
}

constexpr uint32_t mret() {
    return 0x30200073;
}
// M 擴充（Step 8）：R 格式，funct7 = 0000001，funct3 = 0..7 依序是
// MUL、MULH、MULHSU、MULHU、DIV、DIVU、REM、REMU。
constexpr uint32_t m_op(uint32_t f3, uint32_t rd, uint32_t a, uint32_t b_) {
    return r(0x01, b_, a, f3, rd, 0x33);
}
constexpr uint32_t mul(uint32_t rd, uint32_t a, uint32_t b_) {
    return m_op(0, rd, a, b_);
}
constexpr uint32_t mulh(uint32_t rd, uint32_t a, uint32_t b_) {
    return m_op(1, rd, a, b_);
}
constexpr uint32_t mulhsu(uint32_t rd, uint32_t a, uint32_t b_) {
    return m_op(2, rd, a, b_);
}
constexpr uint32_t mulhu(uint32_t rd, uint32_t a, uint32_t b_) {
    return m_op(3, rd, a, b_);
}
constexpr uint32_t div(uint32_t rd, uint32_t a, uint32_t b_) {
    return m_op(4, rd, a, b_);
}
constexpr uint32_t divu(uint32_t rd, uint32_t a, uint32_t b_) {
    return m_op(5, rd, a, b_);
}
constexpr uint32_t rem(uint32_t rd, uint32_t a, uint32_t b_) {
    return m_op(6, rd, a, b_);
}
constexpr uint32_t remu(uint32_t rd, uint32_t a, uint32_t b_) {
    return m_op(7, rd, a, b_);
}

// Zicsr：csr 是 12 位元的 CSR 位址，放在 I 型立即數的位置；立即數版本的 zimm 放在 rs1 的位置。
constexpr uint32_t csr_op(uint32_t f3, uint32_t rd, uint32_t csr, uint32_t src) {
    return csr << 20 | src << 15 | f3 << 12 | rd << 7 | 0x73;
}
constexpr uint32_t csrrw(uint32_t rd, uint32_t csr, uint32_t rs1) {
    return csr_op(1, rd, csr, rs1);
}
constexpr uint32_t csrrs(uint32_t rd, uint32_t csr, uint32_t rs1) {
    return csr_op(2, rd, csr, rs1);
}
constexpr uint32_t csrrc(uint32_t rd, uint32_t csr, uint32_t rs1) {
    return csr_op(3, rd, csr, rs1);
}
constexpr uint32_t csrrwi(uint32_t rd, uint32_t csr, uint32_t zimm) {
    return csr_op(5, rd, csr, zimm);
}
constexpr uint32_t csrrsi(uint32_t rd, uint32_t csr, uint32_t zimm) {
    return csr_op(6, rd, csr, zimm);
}
constexpr uint32_t csrrci(uint32_t rd, uint32_t csr, uint32_t zimm) {
    return csr_op(7, rd, csr, zimm);
}

}  // namespace enc
