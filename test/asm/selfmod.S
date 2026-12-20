# test/asm/selfmod.S — Step 10：自己改寫自己的程式。
# 迴圈跑兩次：第一次執行 patch 那一條（a0 += 1），然後把它改寫成 newinsn（a0 += 100）、fence.i，
# 第二次就要執行新的指令。結果 a0 = 101 才寫 tohost = 1，否則寫 3（第 1 項失敗）。
# 解碼快取若只看 PC，第二次會拿到舊的解碼結果，a0 = 2。連結腳本用 elf_sample.ld。
    .text
    .globl _start
_start:
    li    a0, 0
    li    s1, 2
    la    s2, patch
loop:
patch:
    addi  a0, a0, 1
    lw    t0, newinsn
    sw    t0, 0(s2)            # 改寫 patch 那一條
    fence.i                    # 規格：改寫指令之後要 fence.i，之後的取指令才保證看到新的
    addi  s1, s1, -1
    bnez  s1, loop
    li    t0, 101
    li    t1, 1
    beq   a0, t0, 1f
    li    t1, 3
1:  la    t0, tohost
    sw    t1, 0(t0)
2:  j     2b
newinsn:
    addi  a0, a0, 100          # 只當資料用，不會執行到

    .section .tohost, "aw", @progbits
    .align 6
    .globl tohost
tohost:   .dword 0
    .globl fromhost
fromhost: .dword 0
