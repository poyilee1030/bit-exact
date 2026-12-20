/* test/asm/elf_sample.ld — 照 riscv-tests 的 env/p/link.ld 寫的連結腳本：
   程式從 0x80000000 開始，.tohost 對齊 4 KiB，資料段在後面。 */
OUTPUT_ARCH("riscv")
ENTRY(_start)
SECTIONS
{
  . = 0x80000000;
  .text : { *(.text) }
  . = ALIGN(0x1000);
  .tohost : { *(.tohost) }
  . = ALIGN(0x1000);
  .data : { *(.data) }
  .bss : { *(.bss) }
  _end = .;
}
