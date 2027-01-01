# test/asm/npu_relu.S — Step 17：核心經 MMIO 啟動 NPU 跑一層 ReLU（2×2×1，zero point −5），
# 量出「寫 START 之後的第幾條指令看得到 DONE」（docs/npu-spec.md 第 10 節）。
#
# 這一層的總週期（規格第 9 節）：C_START 4 + dma(8) 17 + dma(4) 17 + 計算 2×2×1 + 1 = 5 + dma(4) 17 = 60。
# 寫 START 的 store 那一步是第 1 個週期，所以 store 之後的第 59 條指令還看到 BUSY、第 60 條看到 DONE：
# 中間放 58 個 nop，接著連讀兩次 STATUS。
    .equ NPU, 0x10010000
    .text
    .globl _start
_start:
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
    sw    t1, 0x3C(t0)      # IN_ZP（只留低 8 位元）
    li    t1, 1
    sw    t1, 0x10(t0)      # CTRL.START：這一步是 NPU 的第 1 個週期
    .rept 58
    nop
    .endr
    lw    a1, 0x14(t0)      # store 之後第 59 條：還在忙（STATUS = 1）
    lw    a2, 0x14(t0)      # 第 60 條：完成（STATUS = 2）
    lw    a3, 0x1C(t0)      # CYCLES
    li    t2, 1
    la    t3, tohost
    sw    t2, 0(t3)
1:  j     1b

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
