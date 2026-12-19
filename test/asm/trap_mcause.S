# test/asm/trap_mcause.S — Step 5 的驗收：故意執行一條非法指令，
# trap 處理程式讀 mcause，照 riscv-tests 的格式（(n << 1) | 1）寫到 tohost。
# 模擬器應該回報「失敗於第 2 項」：2 就是非法指令的 mcause。
#
# tohost 放在固定位址 0x80001000（test_trap_program 把 ToHost 裝置接在那裡）；
# Step 6 有了 ELF 載入器之後，改用 tohost 符號找位址。
    .globl _start
_start:
    la    t0, handler
    csrw  mtvec, t0         # trap 一律跳到 handler
    .word 0x00000000        # 非法指令（全 0 不是合法編碼）
    j     .                 # 不會執行到這裡

    .align 2                # mtvec 要 4 位元組對齊
handler:
    csrr  t1, mcause        # t1 = 2
    slli  t1, t1, 1
    ori   t1, t1, 1         # t1 = (2 << 1) | 1 = 5
    li    t2, 0x80001000
    sw    t1, 0(t2)         # 寫 tohost：模擬器停下
1:  j     1b
