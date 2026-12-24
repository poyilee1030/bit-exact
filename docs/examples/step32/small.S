# docs/examples/step32/small.S — 第 32 章看管線圖用的小程式：加 5 個數。
    .text
    .globl _start
_start:
    la    a1, data
    li    a2, 5
    li    a0, 0
loop:
    lw    t0, 0(a1)
    add   a0, a0, t0        # 等 lw
    addi  a1, a1, 4
    addi  a2, a2, -1
    bnez  a2, loop          # 等 addi，然後跳
    li    t1, 1
    la    t2, tohost
    sw    t1, 0(t2)
1:  j     1b
    .section .tohost, "aw"
    .balign 8
    .globl tohost
tohost: .dword 0
    .data
data: .word 3, 1, 4, 1, 5
