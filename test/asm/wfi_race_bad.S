# test/asm/wfi_race_bad.S — 會睡死的寫法，見 wfi_race.inc。
    .equ SAFE, 0
    .include "wfi_race.inc"
