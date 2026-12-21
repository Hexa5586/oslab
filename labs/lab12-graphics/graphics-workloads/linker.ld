/* SPDX-License-Identifier: MIT */
/* WORKLOADS callers live above the user task's reserved low MMIO pages. */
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
  . = 0x0000000020000000;
  .text : {
    KEEP(*(.text.start))
    *(.text .text.*)
  } :text

  . = ALIGN(0x1000);
  .rodata : {
    *(.rodata .rodata.*)
    *(.srodata .srodata.*)
  } :rodata

  . = ALIGN(0x1000);
  .data : {
    *(.data .data.*)
    *(.sdata .sdata.*)
  } :data

  .bss (NOLOAD) : {
    __oslab_bss_start = .;
    *(.bss .bss.*)
    *(.sbss .sbss.*)
    *(COMMON)
    /* 最后 128 字节可写，紧随其后的未申请堆页不可写。 */
    . = ALIGN(0x1000);
    . += 4096 - 128;
    KEEP(*(.input_edge))
    __oslab_bss_end = .;
  } :data

  . = ALIGN(0x1000);
  __oslab_image_end = .;

  /DISCARD/ : {
    *(.comment)
    *(.note .note.*)
    *(.eh_frame .eh_frame.*)
    *(.riscv.attributes)
  }
}

ASSERT(ADDR(.text) == 0x20000000, "public user text must start above reserved low MMIO")
ASSERT((ADDR(.rodata) & 0xfff) == 0, "public user rodata must be page aligned")
ASSERT((ADDR(.data) & 0xfff) == 0, "public user data must be page aligned")
ASSERT(ADDR(.rodata) >= ALIGN(ADDR(.text) + SIZEOF(.text), 0x1000),
       "public user text and rodata share a page")
ASSERT(ADDR(.data) >= ALIGN(ADDR(.rodata) + SIZEOF(.rodata), 0x1000),
       "public user rodata and data share a page")
ASSERT(__oslab_image_end <= 0x3ffffdf000,
       "public user image overlaps fixed stack guard")


ASSERT((__oslab_bss_end & 4095) == 0, "input probe must end on a page boundary")
