# fw/crt0.S — 韌體的啟動碼：CPU 從這裡開始，做完 C 語言需要的準備再呼叫 main。
#
#   1. 設堆疊指標 sp（C 的區域變數、函式呼叫都要用堆疊）
#   2. 設 gp（C 編譯器用它存取 .sdata／.sbss 這些「小資料」）
#   3. 把 .bss 清成 0（C 規定沒有初值的全域變數是 0）
#   4. 呼叫 main()
#   5. 把 main 的回傳值寫到 tohost：0 → 1（通過）；n → (n << 1) | 1（失敗於第 n 項）
#
# 和 MCU 的 Reset_Handler 比：MCU 的 .data 初值放在 flash，要搬到 RAM；這裡的 ELF 載入器
# 直接把 .data 放在執行位址，所以不用搬。
    .section .text.init, "ax"
    .globl _start
_start:
    la    sp, __stack_top
    .option push
    .option norelax              # 設 gp 的這一條不能被連結器「用 gp 自己」最佳化掉
    la    gp, __global_pointer$
    .option pop
    la    t0, __bss_start
    la    t1, __bss_end
1:  bgeu  t0, t1, 2f             # 一次清一個字（連結腳本把 __bss_end 對齊 4）
    sw    zero, 0(t0)
    addi  t0, t0, 4
    j     1b
2:  call  main
    slli  a0, a0, 1              # tohost = (回傳值 << 1) | 1
    ori   a0, a0, 1
    la    t0, tohost
    sw    a0, 0(t0)
3:  j     3b                     # 模擬器看到 tohost 就停；真的硬體在這裡等

    .section .tohost, "aw", @progbits
    .align 6
    .globl tohost
tohost:   .dword 0
    .globl fromhost
fromhost: .dword 0
