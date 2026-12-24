# scripts/gen_random_rv32.py --seed 3 --length 300
# 縮短：scripts/shrink.py，411 條 → 2 條；原本的錯：sra 的結果不同
#include "random_env.S"
    RANDOM_BEGIN
    RANDOM_ZERO
    li x11, 0xf4251b32
    sra x5, x11, x11
    RANDOM_END
    RANDOM_DATA
    .zero 256
    .word 0, 0, 0  # trap 處理程式用：mcause、mtval、跳到沒有東西的位址之後要回哪裡
