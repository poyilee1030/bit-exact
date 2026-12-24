# test/asm/wfi_race.inc — 等一個旗標：計時器的中斷處理程式設旗標，主程式查旗標、沒有就 wfi（Step 35）。
#
# 每一輪把計時器設在 k 步之後（k = 1 到 40），所以中斷會落在等待迴圈的每一個位置，包括「查完旗標」與 wfi 之間。
# 處理程式把 mtimecmp 設到很遠的未來（放開中斷線），再設旗標：之後再也沒有中斷，睡下去就醒不來。
# SAFE = 1：關中斷 → 查旗標 → wfi → 開中斷。wfi 不看 mstatus.MIE，關著也叫得醒。
# SAFE = 0：開著中斷查旗標、再 wfi（Step 35 之前 fw/drivers/npu.c 的寫法）。
    .equ CLINT, 0x02000000
    .equ MTIMECMP, CLINT + 0x4000
    .equ MTIME, CLINT + 0xBFF8
    .text
    .globl _start
_start:
    la    t0, handler
    csrw  mtvec, t0
    li    s0, MTIMECMP
    li    s1, MTIME
    li    s2, 1                # k：計時器設在幾步之後
    li    t0, -1
    sw    t0, 4(s0)            # 開機時 mtimecmp = 0，已經待決：先推到未來再打開 MTIE
    li    t0, 0x80
    csrw  mie, t0              # MTIE
round:
    li    s3, 0                # 旗標
    csrci mstatus, 8
    lw    t0, 0(s1)
    add   t0, t0, s2
    sw    t0, 0(s0)            # 先寫低半、再寫高半：這裡高半是 0xFFFFFFFF，不會提早觸發
    sw    zero, 4(s0)
    csrsi mstatus, 8           # 開中斷；從這裡起隨時會進來
wait:
.if SAFE
    csrci mstatus, 8
    bnez  s3, done             # 旗標
    wfi
    csrsi mstatus, 8           # 待決的中斷在下一條之前進來
    j     wait
.else
    bnez  s3, done
    wfi
    j     wait
.endif
done:
    csrsi mstatus, 8
    addi  s2, s2, 1
    li    t0, 40
    ble   s2, t0, round
    li    t0, 1
    la    t1, tohost
    sw    t0, 0(t1)
1:  j     1b

    .align 2
handler:
    li    t2, -1
    sw    t2, 4(s0)            # mtimecmp 的高半 = 0xFFFFFFFF：推到未來，中斷線放開
    li    s3, 1
    mret

    .section .tohost, "aw"
    .balign 8
    .globl tohost
tohost: .dword 0
    .balign 64
    .globl fromhost            # 本模型用不到；有它 Spike 才會看 tohost，同一支程式也能在 Spike 上跑
fromhost: .dword 0
