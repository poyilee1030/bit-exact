# test/asm/random_env.S — 隨機指令程式的外框（Step 27）：開頭、trap 處理程式、結尾、資料區。
#
# scripts/gen_random_rv32.py 產生的程式長這樣：
#     #include "random_env.S"
#     RANDOM_BEGIN            設 mtvec、資料區的指標
#     …暫存器的初值、隨機的指令…
#     RANDOM_END              寫 tohost = 1
#
# 三個暫存器保留給外框，隨機的指令只會讀、不會寫：
#   sp（x2）資料區的指標   gp（x3）迴圈的計數   tp（x4）trap 處理程式的暫存
# 程式不檢查答案：每一條指令寫進的值由 Spike 逐條比（scripts/diff_spike.sh）。

    .macro RANDOM_BEGIN
    .text
    .globl _start
_start:
    la    tp, random_trap
    csrw  mtvec, tp
    la    sp, random_data
    li    gp, 0
    li    tp, 0
    .endm

# 縮短後的程式用（scripts/shrink.py）：設初值的 li 可能被刪掉，那時讀到的是開機後的殘值，本模型和 Spike 本來就不同
# （Spike 的開機程式會動 x5、x10、x11）。先全部清成 0，留下來的才是真的那個錯。
    .macro RANDOM_ZERO
    .irp r, 1, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    li    x\r, 0
    .endr
    .endm

    .macro RANDOM_END
    li    t0, 1
    la    t1, tohost
    sw    t0, 0(t1)          # tohost = 1：跑完了
1:  j     1b

# 例外也是測試的一部分：把 mcause、mtval 記在資料區後面，跳過出事的那條指令，回去繼續。
# 出事的指令一定是 4 個位元組（沒有壓縮指令），所以 mepc + 4 就是下一條。
# 只有「取指令失敗」（mcause = 1）不行：mepc 是跳去的那個位址。程式跳之前先把回來的位址放在 264(sp)。
    .align 2                 # mtvec 要 4 位元組對齊
random_trap:
    csrr  tp, mtval
    sw    tp, 260(sp)
    csrr  tp, mcause
    sw    tp, 256(sp)
    addi  tp, tp, -1
    beqz  tp, 1f
    csrr  tp, mepc
    addi  tp, tp, 4
    j     2f
1:  lw    tp, 264(sp)
2:  csrw  mepc, tp
    mret

    .section .tohost, "aw", @progbits
    .align 6
    .globl tohost
tohost:   .dword 0
    .globl fromhost
fromhost: .dword 0
    .endm

# 載入與儲存只碰這 256 個位元組（後面 12 個給 trap 處理程式）。初值由產生器填。
    .macro RANDOM_DATA
    .data
    .align 6
    .globl random_data
random_data:
    .endm
