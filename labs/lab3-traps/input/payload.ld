OUTPUT_ARCH(riscv)
ENTRY(_start)
SECTIONS {
  . = 0x10000;
  .payload : ALIGN(4) {
    KEEP(*(.text.start)) *(.text .text.*)
  }
  /* 字符串和指令仍在同一页，分成两个节，方便反汇编时认出边界。 */
  .rodata : { *(.rodata .rodata.*) *(.srodata .srodata.*) }
  .data : { *(.data .data.*) *(.sdata .sdata.*) }
  .bss (NOLOAD) : ALIGN(8) { *(.bss .bss.*) *(.sbss .sbss.*) }
  /DISCARD/ : { *(.comment) *(.riscv.attributes) *(.eh_frame*) }
}
