/* SPDX-License-Identifier: MIT */
/* Minimal U-mode illegal-instruction fixture: execute the reserved zero word. */
    .section .text.start,"ax",@progbits
    .globl _start
_start:
    .word 0
1:  j 1b

    .section .rodata,"a",@progbits
    .globl shell_recovery_trap_marker
shell_recovery_trap_marker:
    .ascii "SHELL-RECOVERY"

    .section .data,"aw",@progbits
    .align 3
    .globl shell_recovery_trap_data
shell_recovery_trap_data:
    .dword 0
