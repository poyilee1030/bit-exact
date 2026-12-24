# fw/apps/reg_task.S — 檢查「換工作之後暫存器都還是原來的值」的工作本體。
#
# void reg_loop(uint32_t seed, uint32_t loops, uint32_t* out)
#   xn 的起點是 seed + n，每圈加 1（x5 是倒數的圈數）；任何一次換工作把誰弄壞，錯都會一直留到最後。
#   最後 out[n] = xn，正確的值是 seed + n + loops。gp、tp 也拿來用：這一段不讀任何全域變數。
#   只有迴圈本身開著中斷，準備和收尾都關著：錯的就只會是迴圈裡被弄壞的那一個。回傳時中斷是關著的。
    .text
    .globl reg_loop
reg_loop:
    csrci mstatus, 8
    addi  sp, sp, -64
    sw    x1, 0(sp)
    sw    x3, 4(sp)
    sw    x4, 8(sp)
    sw    x8, 12(sp)
    sw    x9, 16(sp)
    sw    x18, 20(sp)
    sw    x19, 24(sp)
    sw    x20, 28(sp)
    sw    x21, 32(sp)
    sw    x22, 36(sp)
    sw    x23, 40(sp)
    sw    x24, 44(sp)
    sw    x25, 48(sp)
    sw    x26, 52(sp)
    sw    x27, 56(sp)
    sw    a2, 60(sp)
    mv    x31, a0
    mv    x5, a1
    addi  x1, x31, 1
    addi  x3, x31, 3
    addi  x4, x31, 4
    addi  x6, x31, 6
    addi  x7, x31, 7
    addi  x8, x31, 8
    addi  x9, x31, 9
    addi  x10, x31, 10
    addi  x11, x31, 11
    addi  x12, x31, 12
    addi  x13, x31, 13
    addi  x14, x31, 14
    addi  x15, x31, 15
    addi  x16, x31, 16
    addi  x17, x31, 17
    addi  x18, x31, 18
    addi  x19, x31, 19
    addi  x20, x31, 20
    addi  x21, x31, 21
    addi  x22, x31, 22
    addi  x23, x31, 23
    addi  x24, x31, 24
    addi  x25, x31, 25
    addi  x26, x31, 26
    addi  x27, x31, 27
    addi  x28, x31, 28
    addi  x29, x31, 29
    addi  x30, x31, 30
    addi  x31, x31, 31
    csrsi mstatus, 8
1:
    addi  x1, x1, 1
    addi  x3, x3, 1
    addi  x4, x4, 1
    addi  x6, x6, 1
    addi  x7, x7, 1
    addi  x8, x8, 1
    addi  x9, x9, 1
    addi  x10, x10, 1
    addi  x11, x11, 1
    addi  x12, x12, 1
    addi  x13, x13, 1
    addi  x14, x14, 1
    addi  x15, x15, 1
    addi  x16, x16, 1
    addi  x17, x17, 1
    addi  x18, x18, 1
    addi  x19, x19, 1
    addi  x20, x20, 1
    addi  x21, x21, 1
    addi  x22, x22, 1
    addi  x23, x23, 1
    addi  x24, x24, 1
    addi  x25, x25, 1
    addi  x26, x26, 1
    addi  x27, x27, 1
    addi  x28, x28, 1
    addi  x29, x29, 1
    addi  x30, x30, 1
    addi  x31, x31, 1
    addi  x5, x5, -1
    bnez  x5, 1b
    csrci mstatus, 8
    addi  sp, sp, -128           # 全部先存起來，才有暫存器可以用
    sw    x1, 4(sp)
    sw    x3, 12(sp)
    sw    x4, 16(sp)
    sw    x5, 20(sp)
    sw    x6, 24(sp)
    sw    x7, 28(sp)
    sw    x8, 32(sp)
    sw    x9, 36(sp)
    sw    x10, 40(sp)
    sw    x11, 44(sp)
    sw    x12, 48(sp)
    sw    x13, 52(sp)
    sw    x14, 56(sp)
    sw    x15, 60(sp)
    sw    x16, 64(sp)
    sw    x17, 68(sp)
    sw    x18, 72(sp)
    sw    x19, 76(sp)
    sw    x20, 80(sp)
    sw    x21, 84(sp)
    sw    x22, 88(sp)
    sw    x23, 92(sp)
    sw    x24, 96(sp)
    sw    x25, 100(sp)
    sw    x26, 104(sp)
    sw    x27, 108(sp)
    sw    x28, 112(sp)
    sw    x29, 116(sp)
    sw    x30, 120(sp)
    sw    x31, 124(sp)
    lw    a2, 188(sp)            # 128 + 60：out
    mv    t0, sp
    li    t1, 32
2:  lw    t2, 0(t0)
    sw    t2, 0(a2)
    addi  t0, t0, 4
    addi  a2, a2, 4
    addi  t1, t1, -1
    bnez  t1, 2b
    addi  sp, sp, 128
    lw    x1, 0(sp)
    lw    x3, 4(sp)
    lw    x4, 8(sp)
    lw    x8, 12(sp)
    lw    x9, 16(sp)
    lw    x18, 20(sp)
    lw    x19, 24(sp)
    lw    x20, 28(sp)
    lw    x21, 32(sp)
    lw    x22, 36(sp)
    lw    x23, 40(sp)
    lw    x24, 44(sp)
    lw    x25, 48(sp)
    lw    x26, 52(sp)
    lw    x27, 56(sp)
    addi  sp, sp, 64
    ret
