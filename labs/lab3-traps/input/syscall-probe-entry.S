.option norvc
.section .text.start,"ax",@progbits
.globl _start
_start:
    call OSLAB_TRAP_SYSCALL_ROLE
1:  j 1b
