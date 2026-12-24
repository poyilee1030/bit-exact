# scripts/gen_random_rv32.py --seed 1 --length 300
# 縮短：scripts/shrink.py，439 條 → 3 條；原本的錯：div 的結果不同
#include "random_env.S"
    RANDOM_BEGIN
    RANDOM_ZERO
    li x21, 0x80000000
    li x20, -1
    div x30, x21, x20
    RANDOM_END
    RANDOM_DATA
    .zero 256
    .word 0, 0, 0  # trap 處理程式用：mcause、mtval、跳到沒有東西的位址之後要回哪裡
