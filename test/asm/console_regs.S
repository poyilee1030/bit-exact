# test/asm/console_regs.S — Step 9：把 console 的每一個暫存器都讀寫一遍，交給 diff_spike 和 Spike 逐指令比。
# 每一個 lbu 的讀值都會出現在紀錄裡，所以這支程式本身就是「暫存器行為和 Spike 一樣」的證據。
# 只印 "ok\n"（loopback 的字元不會印出來）。連結腳本用 elf_sample.ld。
    .text
    .globl _start
_start:
    li    s0, 0x10000000
    # 初值：RBR、IER、IIR、LCR、MCR、LSR、MSR、SCR
    lbu   a0, 0(s0)
    lbu   a0, 1(s0)
    lbu   a0, 2(s0)
    lbu   a0, 3(s0)
    lbu   a0, 4(s0)
    lbu   a0, 5(s0)
    lbu   a0, 6(s0)
    lbu   a0, 7(s0)
    # SCR、IER（只留低 4 位元）、LCR、MCR、FCR、LSR／MSR 寫了不理
    li    t0, 0x5a
    sb    t0, 7(s0)
    lbu   a0, 7(s0)
    li    t0, 0xfd
    sb    t0, 1(s0)
    lbu   a0, 1(s0)
    lbu   a0, 2(s0)          # IIR：開了 THRI
    sb    zero, 1(s0)
    lbu   a0, 2(s0)
    li    t0, 0xc7
    sb    t0, 2(s0)
    sb    zero, 5(s0)
    sb    zero, 6(s0)
    lbu   a0, 5(s0)
    lbu   a0, 6(s0)
    # 除數：DLAB = 1
    li    t0, 0x80
    sb    t0, 3(s0)
    lbu   a0, 0(s0)          # DLL 初值
    li    t0, 0x01
    sb    t0, 0(s0)
    li    t0, 0x02
    sb    t0, 1(s0)
    lbu   a0, 0(s0)
    lbu   a0, 1(s0)
    li    t0, 0x03
    sb    t0, 3(s0)
    lbu   a0, 3(s0)
    # loopback：寫的字元回到接收端
    li    t0, 0x18
    sb    t0, 4(s0)
    li    t0, 0x01
    sb    t0, 1(s0)
    li    t0, 'A'
    sb    t0, 0(s0)
    lbu   a0, 5(s0)          # LSR.DR = 1
    lbu   a0, 2(s0)          # IIR：收到資料
    lbu   a0, 0(s0)          # 'A'
    lbu   a0, 5(s0)
    li    t0, 'B'
    sb    t0, 0(s0)
    li    t0, 0x02
    sb    t0, 2(s0)          # FCR：清空接收佇列
    lbu   a0, 5(s0)
    sb    zero, 1(s0)
    li    t0, 0x08
    sb    t0, 4(s0)          # 關掉 loopback
    # 暫存器在一頁裡重複：0x10000008 = THR、0x1000000d = LSR
    li    t0, 'o'
    sb    t0, 8(s0)
    li    t0, 'k'
    sb    t0, 0(s0)
    li    t0, 10
    sb    t0, 0(s0)
    lbu   a0, 13(s0)
    li    t0, 1
    la    t1, tohost
    sw    t0, 0(t1)
1:  j     1b

    .section .tohost, "aw", @progbits
    .align 6
    .globl tohost
tohost:   .dword 0
    .globl fromhost
fromhost: .dword 0
