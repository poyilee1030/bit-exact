# test/asm/muldiv_sweep.S — Step 8：M 擴充的 8 條指令，對一組邊界值兩兩組合各做一次。
#
# 程式本身不檢查答案：答案交給 Spike。scripts/diff_spike.sh 逐指令比對時，每一條乘除法寫進的
# 暫存器值都要和 Spike 一樣，等於拿 Spike 當另一個獨立的參考，比 18 × 18 × 8 = 2592 個結果。
# 跑完寫 tohost = 1。連結腳本用 elf_sample.ld（和 riscv-tests 一樣的配置）。
    .text
    .globl _start
_start:
    la    s0, pairs          # 目前這一組 (a, b)
    la    s1, pairs_end
loop:
    lw    a0, 0(s0)
    lw    a1, 4(s0)
    mul    t0, a0, a1
    mulh   t1, a0, a1
    mulhsu t2, a0, a1
    mulhu  t3, a0, a1
    div    t4, a0, a1
    divu   t5, a0, a1
    rem    t6, a0, a1
    remu   s2, a0, a1
    addi  s0, s0, 8
    bne   s0, s1, loop
    li    t0, 1
    la    t1, tohost
    sw    t0, 0(t1)          # tohost = 1：跑完了
1:  j     1b

    .data
    .align 2
# 每一個 a 配上每一個 b。值：0、±1、2、3、7、-7、最大、最小、最小 + 1、-2、半字的邊界、交錯的位元。
pairs:
    .irp a, 0, 1, 2, 3, 7, -7, -1, -2, 0x7fffffff, 0x80000000, 0x80000001, 0xffff, 0x10000, 0xffff0000, 0x55555555, 0xaaaaaaaa, 0x12345678, 0xfedcba98
    .irp b, 0, 1, 2, 3, 7, -7, -1, -2, 0x7fffffff, 0x80000000, 0x80000001, 0xffff, 0x10000, 0xffff0000, 0x55555555, 0xaaaaaaaa, 0x12345678, 0xfedcba98
    .word \a, \b
    .endr
    .endr
pairs_end:

    .section .tohost, "aw", @progbits
    .align 6
    .globl tohost
tohost:   .dword 0
    .globl fromhost
fromhost: .dword 0
