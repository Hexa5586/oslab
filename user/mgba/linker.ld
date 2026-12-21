/* SPDX-License-Identifier: MIT */
/* mGBA RV64 ET_EXEC, page-disjoint segments above the low RTC device mapping. */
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
  . = DEFINED(OSLAB_USER_TEXT_ORIGIN) ? OSLAB_USER_TEXT_ORIGIN : 0x200000;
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

ASSERT(ADDR(.text) == (DEFINED(OSLAB_USER_TEXT_ORIGIN) ? OSLAB_USER_TEXT_ORIGIN : 0x200000),
       "mGBA text must start at the selected user program origin")
ASSERT((ADDR(.rodata) & 0xfff) == 0, "C user rodata must be page aligned")
ASSERT((ADDR(.data) & 0xfff) == 0, "C user data must be page aligned")
ASSERT(ADDR(.rodata) >= ALIGN(ADDR(.text) + SIZEOF(.text), 0x1000),
       "C user text and rodata share a page")
ASSERT(ADDR(.data) >= ALIGN(ADDR(.rodata) + SIZEOF(.rodata), 0x1000),
       "C user rodata and data share a page")
ASSERT(__oslab_image_end <= 0x3ffffdf000,
       "C user image overlaps fixed stack guard")
