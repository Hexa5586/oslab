/* Preserve the argc/argv entry registers across the load anchor. */
    .section .text.start,"ax",@progbits
    .globl _start
    .type _start,@function
_start:
    mv s0,a0
    mv s1,a1
    call oslab_workload_anchor
    mv a0,s0
    mv a1,s1
    call oslab_user_main
    li a0,1
    call oslab_rust_sys_exit
1:  j 1b
    .size _start,.-_start
    .section .note.GNU-stack,"",@progbits
