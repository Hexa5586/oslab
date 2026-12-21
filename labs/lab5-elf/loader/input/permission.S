/* 每次只做一种受限访问。若访问成功，程序返回 99，内核将看到正常退出。
 * 测试取指权限时，目标处必须放一条合法指令。空白栈上的零会引发非法指令异常。 */
.section .text.start,"ax",@progbits
.globl _start
_start:
#if ELF_PROBE_KIND == 1
    li t0,0x10000
    sb zero,0(t0)
#elif ELF_PROBE_KIND == 2
    li t0,0x11000
    sb zero,0(t0)
#elif ELF_PROBE_KIND == 3
    li t0,0x12000
    jalr t0
#elif ELF_PROBE_KIND == 4
    li t0,0x3ffffdf000
    lbu t1,0(t0)
#elif ELF_PROBE_KIND == 5
    li t1,0x00008067  /* ret，即 jalr zero, 0(ra) */
    sw t1,0(sp)
    fence.i
    jalr sp
#else
#error unsupported permission probe
#endif
    li a0,99
    li a7,ELF_EXIT_CALL
    ecall
1: j 1b
.section .rodata,"a",@progbits
.quad 0x454c4650524f4245
.section .data,"aw",@progbits
.balign 4
.word 0x00008067  /* ret */
.section .bss,"aw",@nobits
.skip 4097
.section .note.GNU-stack,"",@progbits
