/* Static RV64 ELF, with the two observed data pages separated from code. */
OUTPUT_ARCH(riscv)
ENTRY(_start)
PHDRS { text PT_LOAD FLAGS(5); rodata PT_LOAD FLAGS(4); data PT_LOAD FLAGS(6); }
SECTIONS {
  . = 0x10000;
  .text : { KEEP(*(.text.start)) *(.text .text.*) } :text
  . = ALIGN(0x1000);
  .rodata : { *(.rodata .rodata.*) *(.srodata .srodata.*) } :rodata
  . = OSLAB_DATA_BASE;
  .data : { *(.data .data.*) *(.sdata .sdata.*) } :data
  .bss (NOLOAD) : { *(.bss .bss.*) *(.sbss .sbss.*) *(COMMON) } :data
  /DISCARD/ : { *(.comment) *(.note .note.*) *(.eh_frame .eh_frame.*) *(.riscv.attributes) }
}
ASSERT(ADDR(.rodata) + SIZEOF(.rodata) <= 0x20000, "probe code overlaps observed data")
ASSERT(SIZEOF(.data) == 8192, "probe requires two initialized data pages")
