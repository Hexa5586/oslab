/* SPDX-License-Identifier: MIT */
/* 静态 RV64 用户程序。分开安排代码、常量和可写数据，避免两种权限落在同一页。 */
OUTPUT_ARCH(riscv)
ENTRY(_start)

PHDRS
{
  text PT_LOAD FLAGS(5);
  rodata PT_LOAD FLAGS(4);
  data PT_LOAD FLAGS(6);
}

SECTIONS
{
  . = 0x0000000000010000;
  .text : ALIGN(0x1000) {
    KEEP(*(.text._start))
    *(.text .text.*)
  } :text
  .rodata : ALIGN(0x1000) {
    *(.rodata .rodata.*)
    *(.srodata .srodata.*)
  } :rodata

  . = ALIGN(0x1000);
  .data : ALIGN(0x1000) {
    *(.data .data.*)
    *(.sdata .sdata.*)
  } :data
  .bss (NOLOAD) : ALIGN(0x1000) {
    *(.bss .bss.*)
    *(.sbss .sbss.*)
    *(COMMON)
  } :data

  /DISCARD/ : {
    *(.eh_frame .eh_frame.*)
    *(.comment .comment.*)
    *(.riscv.attributes)
  }
}
