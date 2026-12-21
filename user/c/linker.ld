/* SPDX-License-Identifier: MIT */
/* RV64 用户程序。可执行、只读和读写段各占不同的页，装载时才能分配不同权限。 */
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
  .text : {
    KEEP(*(.text.start))
    *(.text .text.*)
  } :text

  . = ALIGN(0x1000);
  .rodata : {
    *(.rodata .rodata.*)
    *(.srodata .srodata.*)
    /* 即使程序没有字符串，固定的只读 LOAD 段在内存里也不能为空。 */
    . = MAX(., 1);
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
    /* 没有全局变量的程序也保留一个可写字节。与只读段一样，段内的 . 从 0 开始。 */
    . = MAX(., SIZEOF(.data) == 0 ? 1 : 0);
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

ASSERT(ADDR(.text) == 0x10000, "C user text must start at 0x10000")
ASSERT((ADDR(.rodata) & 0xfff) == 0, "C user rodata must be page aligned")
ASSERT((ADDR(.data) & 0xfff) == 0, "C user data must be page aligned")
ASSERT(ADDR(.rodata) >= ALIGN(ADDR(.text) + SIZEOF(.text), 0x1000),
       "C user text and rodata share a page")
ASSERT(ADDR(.data) >= ALIGN(ADDR(.rodata) + SIZEOF(.rodata), 0x1000),
       "C user rodata and data share a page")
ASSERT(__oslab_image_end <= 0x3ffffdf000,
       "C user image overlaps fixed stack guard")
