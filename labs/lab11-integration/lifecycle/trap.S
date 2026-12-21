/* SPDX-License-Identifier: MIT */
/*
 * Minimal public workload used to exercise task-trap completion.
 * The all-zero word is an illegal RISC-V instruction; the loop is reachable
 * only if the target incorrectly resumes execution after the trap.
 */
    .section .text.start,"ax",@progbits
    .globl _start
_start:
    .word 0
1:
    j 1b

/* Keep each permission-separated user ELF PT_LOAD nonempty for the ELF audit. */
    .section .rodata,"a",@progbits
    .byte 0
    .section .data,"aw",@progbits
    .byte 0
