# docs/examples/step01/hello_tohost.S — 第一章用來試交叉編譯器與 Spike 的最小 RV32 程式。
#
# 做兩件事：把 55 放進 a0 暫存器，然後在 tohost 寫 1。
# tohost 是 riscv-tests 與 Spike 約定的「回報信箱」：寫 1 代表「測試通過，可以結束」。
# Spike 看到之後就停下模擬，結束碼 0。
    .globl _start
_start:
    li   a0, 55          # a0 = 55（li 是「載入立即數」的虛擬指令）
    li   t0, 1
    la   t1, tohost      # t1 = tohost 的位址
    sw   t0, 0(t1)       # 在 tohost 寫 1 → Spike 結束
1:  j    1b              # Spike 要過一小段時間才去看 tohost，這段時間在這裡空轉

    .data
    .align 3
    .globl tohost        # Spike 靠符號名稱找到這兩個位址
tohost:   .dword 0
    .globl fromhost
fromhost: .dword 0
