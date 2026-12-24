# fw/minirtos/switch.S — 換工作（Step 36）：所有 trap 的入口，mtvec 指到這裡。
#
# 1. 把被打斷的工作的暫存器全部存到它自己的堆疊
# 2. 呼叫 sched_switch(現在的 sp, mcause)：回傳下一個工作的 sp
# 3. 換成那個 sp，從那邊的堆疊還原全部暫存器，mret
# 換工作就是第 3 步那一條 mv：之後讀到的每一個值，都是另一個工作的。
#
# 存檔的樣子（128 位元組，32 個字；sched.c 用同樣的位置假造「第一次」的存檔）：
#   0(sp) mepc    4(sp) x1    8(sp) mstatus（x2 就是 sp，不用存在這裡）    4n(sp) xn
# 一般的中斷（npu_trap.S）只存 16 個：s0–s11 由 C 函式保證還原。換工作不行：C 函式回來之前，
# 別的工作已經跑過了，它改的 s0–s11 沒有人會還原。
    .text
    .globl sched_trap_entry
    .align 2
sched_trap_entry:
    addi  sp, sp, -128
    sw    x1, 4(sp)         # ra
    sw    x3, 12(sp)        # gp
    sw    x4, 16(sp)        # tp
    sw    x5, 20(sp)        # t0
    sw    x6, 24(sp)        # t1
    sw    x7, 28(sp)        # t2
    sw    x8, 32(sp)        # s0
    sw    x9, 36(sp)        # s1
    sw    x10, 40(sp)       # a0
    sw    x11, 44(sp)       # a1
    sw    x12, 48(sp)       # a2
    sw    x13, 52(sp)       # a3
    sw    x14, 56(sp)       # a4
    sw    x15, 60(sp)       # a5
    sw    x16, 64(sp)       # a6
    sw    x17, 68(sp)       # a7
    sw    x18, 72(sp)       # s2
    sw    x19, 76(sp)       # s3
    sw    x20, 80(sp)       # s4
    sw    x21, 84(sp)       # s5
    sw    x22, 88(sp)       # s6
    sw    x23, 92(sp)       # s7
    sw    x24, 96(sp)       # s8
    sw    x25, 100(sp)      # s9
    sw    x26, 104(sp)      # s10
    sw    x27, 108(sp)      # s11
    sw    x28, 112(sp)      # t3
    sw    x29, 116(sp)      # t4
    sw    x30, 120(sp)      # t5
    sw    x31, 124(sp)      # t6
    csrr  t0, mepc
    sw    t0, 0(sp)
    csrr  t0, mstatus
    sw    t0, 8(sp)
    .option push
    .option norelax
    la    gp, __global_pointer$  # 被打斷的工作可能拿 gp 去做別的事；下面的 C 函式要用它
    .option pop
    mv    a0, sp
    csrr  a1, mcause
    call  sched_switch
    mv    sp, a0                 # 換工作
    lw    t0, 0(sp)
    csrw  mepc, t0
    lw    t0, 8(sp)
    csrw  mstatus, t0            # MPIE、MPP：mret 之後回到 M 模式、中斷打開
    lw    x1, 4(sp)         # ra
    lw    x3, 12(sp)        # gp
    lw    x4, 16(sp)        # tp
    lw    x5, 20(sp)        # t0
    lw    x6, 24(sp)        # t1
    lw    x7, 28(sp)        # t2
    lw    x8, 32(sp)        # s0
    lw    x9, 36(sp)        # s1
    lw    x10, 40(sp)       # a0
    lw    x11, 44(sp)       # a1
    lw    x12, 48(sp)       # a2
    lw    x13, 52(sp)       # a3
    lw    x14, 56(sp)       # a4
    lw    x15, 60(sp)       # a5
    lw    x16, 64(sp)       # a6
    lw    x17, 68(sp)       # a7
    lw    x18, 72(sp)       # s2
    lw    x19, 76(sp)       # s3
    lw    x20, 80(sp)       # s4
    lw    x21, 84(sp)       # s5
    lw    x22, 88(sp)       # s6
    lw    x23, 92(sp)       # s7
    lw    x24, 96(sp)       # s8
    lw    x25, 100(sp)      # s9
    lw    x26, 104(sp)      # s10
    lw    x27, 108(sp)      # s11
    lw    x28, 112(sp)      # t3
    lw    x29, 116(sp)      # t4
    lw    x30, 120(sp)      # t5
    lw    x31, 124(sp)      # t6
    addi  sp, sp, 128
    mret
