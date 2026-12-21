/* Only a U entry and exit; the selected kernel supplies mapping and traps. */
.option norvc
.section .text.start,"ax",@progbits
.globl _start
_start:
    call OSLAB_TRAP_ROLE
    li a7, 93
    ecall
1:  j 1b
.section .rodata,"a",@progbits
.byte 0x54
.section .data,"aw",@progbits
.quad 0x74726170
.section .bss,"aw",@nobits
.balign 8
.zero 8
