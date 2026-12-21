/* 用户程序把返回值写到自己的数据段。yield 让内核有机会在两次申请之间调整可用页数。 */
.option norvc
.section .text.start,"ax",@progbits
.globl _start
.macro BREAK address
    li a0,\address
    li a7,214
    ecall
.endm
.macro FACT index,reg
    sd \reg,(\index*8)(s0)
.endm
.macro PAUSE stage
    li t0,\stage
    FACT 30,t0
    li a7,124
    ecall
.endm
_start:
    li s0,0x12000
#if BRK_CASE == 0
    BREAK 0
    FACT 0,a0
    BREAK 0x13001
    FACT 1,a0
    li t0,0x13000
    lbu t1,0(t0)
    FACT 2,t1
    li t1,0x5a
    sb t1,0(t0)
    BREAK 0x14011
    FACT 3,a0
    li t0,0x14000
    lbu t1,0(t0)
    FACT 4,t1
    li t1,0x6b
    sb t1,0(t0) /* 收缩后只剩地址 0x14000 仍在堆内。 */
    BREAK 0x14001
    FACT 5,a0
    li t0,0x14000
    lbu t1,0(t0)
    FACT 6,t1
    BREAK 0x13007
    FACT 7,a0
    li t0,0x13000
    lbu t1,0(t0)
    FACT 8,t1
    BREAK 0x13009
    FACT 9,a0
    PAUSE 1
    li t0,1
    FACT 31,t0
    li t0,0x14000
    lbu t1,0(t0) /* 整页已撤销，应在此异常终止。 */
#elif BRK_CASE == 1
    BREAK 0
    FACT 0,a0
    BREAK 0x12fff
    FACT 1,a0
    BREAK 0x3ffffdf001
    FACT 2,a0
    BREAK -1
    FACT 3,a0
    BREAK 0
    FACT 4,a0
    PAUSE 1
    li t0,1
    FACT 31,t0
    li t0,0x3ffffdf000
    lbu t1,0(t0)
#elif BRK_CASE == 2
    BREAK 0x13001
    FACT 0,a0
    li t0,0x13000
    li t1,0x5a
    sb t1,0(t0)
    PAUSE 1
    BREAK 0x15001
    FACT 1,a0
    BREAK 0
    FACT 2,a0
    li t0,0x13000
    lbu t1,0(t0)
    FACT 3,t1
    PAUSE 2
    li t0,1
    FACT 31,t0
    li t0,0x14000
    lbu t1,0(t0)
#elif BRK_CASE == 3
    BREAK 0x15000
    FACT 0,a0
    li t0,0x13ffe
    li t1,0x41
    sb t1,0(t0)
    li t1,0x42
    sb t1,1(t0)
    li t1,0x43
    sb t1,2(t0)
    li t1,0x44
    sb t1,3(t0)
    li a0,1
    mv a1,t0
    li a2,4
    li a7,64
    ecall
    FACT 1,a0
    BREAK 0x14000
    FACT 2,a0
    li a0,1
    li a1,0x13ffe
    li a2,4
    li a7,64
    ecall
    FACT 3,a0
    li t0,0x13ffe
    lbu t1,0(t0)
    FACT 4,t1
    li a0,1
    li a1,-2
    li a2,4
    li a7,64
    ecall
    FACT 5,a0
#elif BRK_CASE == 4
#if BRK_ROLE == 2
    BREAK 0x13001
    FACT 0,a0
    li t0,0x13000
    lbu t1,0(t0)
    FACT 1,t1
    li t0,0x20000 /* 这张页先前属于 A，检查页中每个字节。 */
    li t1,4096
    li t2,0
1:  lbu t3,0(t0)
    or t2,t2,t3
    addi t0,t0,1
    addi t1,t1,-1
    bnez t1,1b
    FACT 2,t2
#else
    BREAK 0x14000
    FACT 0,a0
    li t0,0x13000
    li t1,4096
    li t2,0xa5
1:  sb t2,0(t0)
    addi t0,t0,1
    addi t1,t1,-1
    bnez t1,1b
    PAUSE 1
#endif
#else
#error BRK_CASE不在课程登记范围
#endif
    li t0,2
    FACT 31,t0
    li a0,0
    li a7,93
    ecall
1:  j 1b
.section .rodata,"a",@progbits
.quad 0x42524b5048595349
.section .data,"aw",@progbits
.globl oslab_brk_course_result
oslab_brk_course_result:
.zero 256
.section .bss,"aw",@nobits
.space 1
.section .note.GNU-stack,"",@progbits
