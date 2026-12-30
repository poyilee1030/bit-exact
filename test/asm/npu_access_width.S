# test/asm/npu_access_width.S — Step 45：NPU 只收對齊的 4 個位元組（docs/npu-spec.md 第 6 節）。
#
# 其他寬度的讀要收到 load access fault（mcause = 5），寫要收到 store access fault（mcause = 7），暫存器不變。
# 模擬器與 QEMU 都跑這一支：qtest 看不到存取錯誤（寬度不對時只讀到 0），一定要用真的指令測。
# 最後順便看中斷線有沒有接到核心（mip.MEIP）。
# tohost：1 = 通過；(n << 1) | 1 = 第 n 項不對。
    .equ NPU, 0x10010000

# 第 n 項：執行 insn，預期 mcause 是 want（0 = 沒有例外）。
    .macro CASE n, want, insn:vararg
    li    s0, \n
    li    s1, \want
    li    s2, 0
    \insn
    bne   s2, s1, fail
    .endm

    .text
    .globl _start
_start:
    la    t0, handler
    csrw  mtvec, t0
    li    a0, NPU
    li    a1, 0x12345678

    CASE  1, 0, sw a1, 0x24(a0)     # 先放一個值：IN_ADDR
    CASE  2, 0, lw a2, 0x24(a0)
    li    s0, 3
    bne   a2, a1, fail
    CASE  4, 5, lb a2, 0x24(a0)
    CASE  5, 5, lbu a2, 0x25(a0)
    CASE  6, 5, lh a2, 0x24(a0)
    CASE  7, 5, lhu a2, 0x26(a0)
    CASE  8, 7, sb zero, 0x24(a0)
    CASE  9, 7, sh zero, 0x26(a0)
    CASE 10, 0, lw a2, 0x24(a0)
    li    s0, 11
    bne   a2, a1, fail              # 上面的寫入都沒有作用
    CASE 12, 0, lw a2, 0x7FC(a0)    # 沒有列出的位址：讀回 0，不是例外
    li    s0, 13
    bnez  a2, fail

    # 中斷線接到核心的 MEIP：LAYER_ADDR 是 0，不在 RAM 裡，啟動之後 C_START 個週期報錯、拉線（規格 7.2）。
    li    s0, 14
    li    t0, 2                     # CTRL = IRQ_EN：什麼都還沒發生，線是低的
    sw    t0, 0x10(a0)
    nop
    csrr  t1, mip
    srli  t1, t1, 11
    andi  t1, t1, 1
    bnez  t1, fail
    li    s0, 15
    li    t0, 3                     # IRQ_EN | START
    sw    t0, 0x10(a0)
    li    t2, 10000000              # QEMU 的時鐘跟著電腦走，要等多久說不準：等到為止，但不永遠等
1:  csrr  t1, mip
    srli  t1, t1, 11
    andi  t1, t1, 1
    bnez  t1, 2f
    addi  t2, t2, -1
    bnez  t2, 1b
    j     fail
2:  li    t0, 1
    j     done
fail:
    slli  t0, s0, 1
    ori   t0, t0, 1
done:
    la    t1, tohost
    sw    t0, 0(t1)
1:  j     1b

    .align 2
handler:                            # 記下原因，跳過那一條
    csrr  s2, mcause
    csrr  t2, mepc
    addi  t2, t2, 4
    csrw  mepc, t2
    mret

    .section .tohost, "aw", @progbits
    .align 6
    .globl tohost
tohost: .dword 0
