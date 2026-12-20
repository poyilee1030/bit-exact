# test/asm/npu_irq.S — Step 18：NPU 做完一層時拉起中斷線，核心在下一條指令之前進 trap。
#
# 同一層 ReLU（59 週期，見 npu_relu.S）。這次寫 START 時一起寫 IRQ_EN，接著跑 100 個 addi a4 += 1。
# 寫 START 的 store 那一步是第 1 個週期，第 59 步走完時 DONE 設起、中斷線拉起，
# 所以 store 之後的第 58 個 addi 做完、第 59 個 addi 還沒做時進 trap：mepc 是第 59 個 addi，a4 = 58。
# 處理程式記下 mepc、mcause、a4，寫 1 清 DONE（放開中斷線），mret 回去把剩下的 addi 做完：最後 a4 = 100。
    .equ NPU, 0x10010000
    .text
    .globl _start
_start:
    la    t1, handler
    csrw  mtvec, t1
    li    t1, 0x800
    csrw  mie, t1           # MEIE
    csrsi mstatus, 8        # MIE
    li    t0, NPU
    la    t1, layer
    sw    t1, 0x20(t0)      # LAYER_ADDR
    la    t1, input
    sw    t1, 0x24(t0)      # IN_ADDR
    la    t1, output
    sw    t1, 0x28(t0)      # OUT_ADDR
    li    t1, 2
    sw    t1, 0x30(t0)      # IN_H
    sw    t1, 0x34(t0)      # IN_W
    li    t1, 1
    sw    t1, 0x38(t0)      # IN_C
    li    t1, -5
    sw    t1, 0x3C(t0)      # IN_ZP
    li    a4, 0
    li    t1, 3
start_store:
    sw    t1, 0x10(t0)      # CTRL = IRQ_EN | START：這一步是 NPU 的第 1 個週期
    .rept 100
    addi  a4, a4, 1
    .endr
    la    a0, start_store   # 給測試算「第 59 個 addi」的位址
    li    t2, 1
    la    t3, tohost
    sw    t2, 0(t3)
1:  j     1b

    .align 2
handler:                    # 只用主程式碰不到的 t5、a3、a5–a7（中斷可能打斷任何一條指令，所以不存也不能動別的）
    csrr  a5, mepc
    csrr  a6, mcause
    mv    a7, a4
    li    t5, 2
    sw    t5, 0x14(t0)      # STATUS.DONE 寫 1 清除：中斷線放開
    lw    a3, 0x1C(t0)      # CYCLES
    mret

    .data
    .align 2
layer:  .word 5, 0          # 種類 5（relu）、B = 0
input:  .byte 3, -7, 10, -128
output: .byte 0x55, 0x55, 0x55, 0x55

    .section .tohost, "aw", @progbits
    .align 6
    .globl tohost
tohost:   .dword 0
    .globl fromhost
fromhost: .dword 0
