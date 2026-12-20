# test/asm/console_hello.S — Step 9：往 console（0x10000000，和 Spike 的 UART 同一個位址）寫 "Hi\n"，
# 讀一次 LSR（偏移 5），再寫 tohost = 1。連結腳本用 elf_sample.ld。
    .text
    .globl _start
_start:
    li    t0, 0x10000000
    li    t1, 'H'
    sb    t1, 0(t0)
    li    t1, 'i'
    sb    t1, 0(t0)
    li    t1, 10
    sb    t1, 0(t0)
    lbu   a0, 5(t0)          # LSR：0x60（傳送端空的）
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
