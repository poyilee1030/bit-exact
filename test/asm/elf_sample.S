# test/asm/elf_sample.S — Step 6 的 ELF 載入器測試用：有 .text、.data、.bss、.tohost 四段。
# 程式本身：讀 .data 裡的一個字到 a0，寫一個 .bss 的字，再寫 1 到 tohost（通過）。
    .text
    .globl _start
_start:
    la    t0, value
    lw    a0, 0(t0)         # a0 = 0x12345678（.data 有被載入的話）
    la    t1, scratch
    lw    a1, 0(t1)         # a1 = 0（.bss 要補 0）
    sw    a0, 0(t1)
    li    t2, 1
    la    t3, tohost
    sw    t2, 0(t3)         # tohost = 1：通過
1:  j     1b

    .data
value:  .word 0x12345678
        .word 0xCAFEF00D

    .bss
    .align 4
scratch: .space 64

    # riscv-tests 的 link.ld 也把 tohost 放在自己的段、對齊 64 位元組。
    .section .tohost, "aw", @progbits
    .align 6
    .globl tohost
tohost:   .dword 0
    .globl fromhost
fromhost: .dword 0
