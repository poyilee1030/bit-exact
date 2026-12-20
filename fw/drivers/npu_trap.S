# fw/drivers/npu_trap.S — 中斷（與例外）的入口：mtvec 指到這裡（direct 模式，所有 trap 同一個入口）。
#
# 硬體進 trap 時只改了 pc、mepc、mcause、mstatus，其他暫存器還是被打斷的程式的值。
# C 函式會用掉「呼叫端保存」的暫存器（ra、t0–t6、a0–a7，psABI），所以先存起來、呼叫 C、再還原、mret。
# 被呼叫端保存的 s0–s11 由 C 函式自己負責，不用存。堆疊保持 16 位元組對齊。
    .text
    .globl npu_trap_entry
    .align 2
npu_trap_entry:
    addi  sp, sp, -64
    sw    ra,  0(sp)
    sw    t0,  4(sp)
    sw    t1,  8(sp)
    sw    t2, 12(sp)
    sw    a0, 16(sp)
    sw    a1, 20(sp)
    sw    a2, 24(sp)
    sw    a3, 28(sp)
    sw    a4, 32(sp)
    sw    a5, 36(sp)
    sw    a6, 40(sp)
    sw    a7, 44(sp)
    sw    t3, 48(sp)
    sw    t4, 52(sp)
    sw    t5, 56(sp)
    sw    t6, 60(sp)
    csrr  a0, mcause
    csrr  a1, mepc
    call  npu_trap_handler
    lw    ra,  0(sp)
    lw    t0,  4(sp)
    lw    t1,  8(sp)
    lw    t2, 12(sp)
    lw    a0, 16(sp)
    lw    a1, 20(sp)
    lw    a2, 24(sp)
    lw    a3, 28(sp)
    lw    a4, 32(sp)
    lw    a5, 36(sp)
    lw    a6, 40(sp)
    lw    a7, 44(sp)
    lw    t3, 48(sp)
    lw    t4, 52(sp)
    lw    t5, 56(sp)
    lw    t6, 60(sp)
    addi  sp, sp, 64
    mret                     # 回到 mepc（被打斷、還沒執行的那條指令），MIE ← MPIE
