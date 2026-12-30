/* fw/link.ld — 韌體的連結腳本。
   記憶體只有一塊 RAM（0x80000000 起 16 MiB，和 System 一樣）：程式、資料、堆疊都在裡面。
   ELF 載入器直接把 .data 放到執行位址，所以不像 MCU 要從 flash 搬 .data（見 crt0.S）。
   .tohost 單獨一段、對齊 4 KiB（和 riscv-tests 的 link.ld 一樣）。 */
OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
  RAM (rwx) : ORIGIN = 0x80000000, LENGTH = 16M
}

SECTIONS
{
  .text : {
    KEEP(*(.text.init))        /* crt0 的 _start 一定放在最前面：入口 = 0x80000000 */
    *(.text .text.*)
  } > RAM
  .rodata : { *(.rodata .rodata.* .srodata .srodata.*) } > RAM
  /* 對齊寫在段的位址上：用了 MEMORY 區域時，段外面的「. = ALIGN(…)」不一定會生效。 */
  .tohost ALIGN(0x1000) : { *(.tohost) } > RAM
  /* .data 從下一頁開始，讓 tohost 自己佔一頁：QEMU 裡只要一頁有一個位元組是裝置，整頁的讀寫都走慢的路（Step 44）。
     和模擬器、Spike 上的結果無關。 */
  .data ALIGN(0x1000) : {
    *(.data .data.*)
    /* gp 指在小資料區的中間往後 0x800：12 位元有號位移可以從 gp 往前後各搆到 2 KiB。 */
    __global_pointer$ = . + 0x800;
    *(.sdata .sdata.*)
  } > RAM
  .bss (NOLOAD) : {
    . = ALIGN(4);              /* crt0 一次清一個字（sw）：開頭也要對齊 */
    __bss_start = .;
    *(.bss .bss.* .sbss .sbss.* COMMON)
    . = ALIGN(4);
    __bss_end = .;
  } > RAM
  _end = .;
  /* 堆疊從 RAM 的最後往下長；16 位元組對齊是 RISC-V psABI 的要求。 */
  __stack_top = ORIGIN(RAM) + LENGTH(RAM);
}
