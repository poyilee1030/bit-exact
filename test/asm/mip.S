# test/asm/mip.S — 讀寫 mip（Step 35），和 Spike 逐指令比對：開機時 MTIP 就是 1（mtimecmp 從 0 開始）；
# MSIP、MTIP、MEIP 都由裝置拉，軟體寫不進去；mtimecmp 設到最大之後 MTIP 放開。
    .section .text.init,"ax"
    .globl _start
_start:
    csrr x5, mip             # MTIP = 1
    csrw mip, x0
    csrr x6, mip
    li x7, 0x888
    csrrs x8, mip, x7
    csrrc x9, mip, x7
    csrr x10, mip
    li x11, 0x02004000
    li x12, -1
    sw x12, 0(x11)
    sw x12, 4(x11)
    csrr x13, mip            # 0
    csrw mip, x7
    csrr x14, mip
    li x1, 1
    la x2, tohost
    sw x1, 0(x2)
1:  j 1b
    .section .tohost,"aw",@progbits
    .align 6
    .globl tohost
tohost: .dword 0
    .globl fromhost
fromhost: .dword 0
