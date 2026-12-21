    .section .text.start,"ax",@progbits
    .globl _start
    .type _start, @function
_start:
    /* Preserve the RV64 user-entry argument registers while the load anchor runs. */
    mv s0, a0
    mv s1, a1
    call oslab_workload_anchor
    mv a0, s0
    mv a1, s1
    call oslab_user_main
    li a0, 1
    call oslab_sys_exit
1:  j 1b
    .size _start, .-_start

    .section .note.GNU-stack,"",@progbits
