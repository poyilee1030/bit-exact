# test/asm/sum_1_to_10.S — Step 4 的驗收：加總 1 到 10，結果放在 a0（x10）。
# 由 test/CMakeLists.txt 用交叉組譯器組譯、objcopy 成純二進位，test_hart.cpp 載入 RAM 執行。
    .globl _start
_start:
    li   a0, 0          # a0 = 總和
    li   t0, 1          # t0 = i
    li   t1, 11         # t1 = 迴圈上限（i 到 10 為止）
loop:
    add  a0, a0, t0     # 總和 += i
    addi t0, t0, 1      # i += 1
    bne  t0, t1, loop   # i != 11 就再來一次
done:
    j    done           # 停在這裡：測試看到 PC 到這個位址就結束
