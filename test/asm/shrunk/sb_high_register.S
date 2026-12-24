# scripts/gen_random_rv32.py --seed 17 --length 300
# 縮短：scripts/shrink.py，408 條 → 3 條；原本的錯：lhu 的結果不同
#include "random_env.S"
    RANDOM_BEGIN
    RANDOM_ZERO
    lhu x29, 114(sp)
    sb x29, 190(sp)
    lhu x29, 190(sp)
    RANDOM_END
    RANDOM_DATA
    .word 0x80000001
    .word 0x00000000
    .word 0x55555555
    .word 0x00800000
    .word 0x00000010
    .word 0x00000007
    .word 0x10000000
    .word 0x00000000
    .word 0x8e470765
    .word 0x00000000
    .word 0xfd486853
    .word 0xd464af20
    .word 0x00020000
    .word 0x7ffffffe
    .word 0x0f0b83da
    .word 0xc00c8a5a
    .word 0x00007fff
    .word 0x80000001
    .word 0x7fffffff
    .word 0x000000ff
    .word 0x0aab129a
    .word 0xaaaaaaaa
    .word 0x00000002
    .word 0x81cf5f1a
    .word 0x00000080
    .word 0xffff8000
    .word 0xcb939ac7
    .word 0x56734063
    .word 0x39995a5d
    .word 0x00000020
    .word 0x7fffffff
    .word 0xffff8000
    .word 0x00000080
    .word 0x00004000
    .word 0x80000001
    .word 0x08000000
    .word 0x00080000
    .word 0x00002000
    .word 0x00000080
    .word 0x80000000
    .word 0x00010000
    .word 0x10000000
    .word 0x8f77dc4e
    .word 0x00004000
    .word 0x02000000
    .word 0x00000100
    .word 0x00008000
    .word 0xd28b4faf
    .word 0x0000007f
    .word 0x31860870
    .word 0x00000100
    .word 0x73fe247f
    .word 0xfffffffe
    .word 0x7d725de0
    .word 0x00000000
    .word 0x94af9a7e
    .word 0x21e4bc30
    .word 0x347c00ce
    .word 0x81013078
    .word 0x01000000
    .word 0xaaaaaaaa
    .word 0x000000ff
    .word 0x00000001
    .word 0x00000080
    .word 0, 0, 0  # trap 處理程式用：mcause、mtval、跳到沒有東西的位址之後要回哪裡
