/* concurrent-isolation same-VA probe section; RV64 user image segments otherwise apply. */
OUTPUT_ARCH(riscv)
ENTRY(_start)
PHDRS { text PT_LOAD FLAGS(5); rodata PT_LOAD FLAGS(4); data PT_LOAD FLAGS(6); }
SECTIONS {
  . = 0x0000000000010000;
  .text : { KEEP(*(.text.start)) *(.text .text.*) } :text
  . = ALIGN(0x1000);
  .rodata : { *(.rodata .rodata.*) *(.srodata .srodata.*) } :rodata
  . = 0x0000000000040000;
  .concurrent_probe : { KEEP(*(.concurrent_probe)) } :data
  .data : { *(.data .data.*) *(.sdata .sdata.*) } :data
  .bss (NOLOAD) : { *(.bss .bss.*) *(.sbss .sbss.*) *(COMMON) } :data
  . = ALIGN(0x1000);
  __oslab_image_end = .;
  /DISCARD/ : { *(.comment) *(.note .note.*) *(.eh_frame .eh_frame.*)
                *(.riscv.attributes) }
}
ASSERT(ADDR(.text) == 0x10000, "CONCURRENT text must start at 0x10000 user base")
ASSERT(ADDR(.concurrent_probe) == 0x40000, "CONCURRENT isolation probe VA is fixed")
ASSERT((ADDR(.rodata) & 0xfff) == 0, "CONCURRENT rodata must be page aligned")
ASSERT(ADDR(.rodata) + SIZEOF(.rodata) <= ADDR(.concurrent_probe),
       "CONCURRENT rodata overlaps isolation probe")
ASSERT(__oslab_image_end <= 0x3ffffdf000,
       "CONCURRENT image overlaps fixed stack guard")
