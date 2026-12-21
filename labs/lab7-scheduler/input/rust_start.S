    .section .text.start,"ax",@progbits
    .globl _start
    .type _start,@function
_start:
    mv a2, sp
    call oslab_user_main
    li a0, 1
    call oslab_rust_sys_exit
1:  j 1b
    .size _start,.-_start
    .section .note.GNU-stack,"",@progbits
