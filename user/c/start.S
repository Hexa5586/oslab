/* SPDX-License-Identifier: MIT */
/* 内核已把 argc、argv 放进 a0、a1，直接传给 main。
 * main 的返回值也在 a0。用 tail 交给 exit，之后不再回到这里。 */
    .section .text.start,"ax",@progbits
    .globl _start
    .type _start,@function
_start:
    call main
    tail oslab_sys_exit
    .size _start, .-_start
    .section .note.GNU-stack,"",@progbits
