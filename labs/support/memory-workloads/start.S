/* The standard argument stack supplies argc and argv; no test syscall. */
    .section .text.start,"ax",@progbits
    .globl _start
_start:
    ld a0, 0(sp)
    addi a1, sp, 8
    call oslab_memory_probe_main
    li a7, 93
    ecall
1:  j 1b
    .section .note.GNU-stack,"",@progbits
