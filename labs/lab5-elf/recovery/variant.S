/* U-mode instruction-fetch reuse probe. The two builds differ only in the
 * exit status, so executable bytes at the same virtual address must change. */

    .section .text.start,"ax",@progbits
    .globl _start
    .type _start, @function
_start:
    li a0, OSLAB_EXIT_STATUS
    li a7, OSLAB_SYS_EXIT
    ecall
1:  j 1b
    .size _start, .-_start

    .section .rodata,"a",@progbits
    .quad 0x5449534942564945

    .section .data,"aw",@progbits
    .quad 0x1291291291291290

    .section .bss,"aw",@nobits
    .skip 4097

    .section .note.GNU-stack,"",@progbits
