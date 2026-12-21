/* 每个片段单独链接到 0x10000。用户程序把观测值写在自己的 0x30000 页。
 * 这里禁用压缩指令，便于在反汇编里逐条对照返回位置。 */
.option norvc
.section .text.oslab_trap_registers,"ax",@progbits
.balign 4
.globl oslab_trap_registers
oslab_trap_registers:
    li x1, 4097
    li x2, 135152
    li x3, 4099
    li x4, 4100
    li x5, 4101
    li x6, 4102
    li x7, 4103
    li x8, 4104
    li x9, 4105
    li x10, 4106
    li x11, 4107
    li x12, 4108
    li x13, 4109
    li x14, 4110
    li x15, 4111
    li x16, 4112
    li x17, 2147483647
    li x18, 4114
    li x19, 4115
    li x20, 4116
    li x21, 4117
    li x22, 4118
    li x23, 4119
    li x24, 4120
    li x25, 4121
    li x26, 4122
    li x27, 4123
    li x28, 4124
    li x29, 4125
    li x30, 4126
    li x31, 196608
    ecall
    sd a0, 80(t6)
    sd x1, 8(t6)
    sd x2, 16(t6)
    sd x3, 24(t6)
    sd x4, 32(t6)
    sd x5, 40(t6)
    sd x6, 48(t6)
    sd x7, 56(t6)
    sd x8, 64(t6)
    sd x9, 72(t6)
    sd x11, 88(t6)
    sd x12, 96(t6)
    sd x13, 104(t6)
    sd x14, 112(t6)
    sd x15, 120(t6)
    sd x16, 128(t6)
    sd x17, 136(t6)
    sd x18, 144(t6)
    sd x19, 152(t6)
    sd x20, 160(t6)
    sd x21, 168(t6)
    sd x22, 176(t6)
    sd x23, 184(t6)
    sd x24, 192(t6)
    sd x25, 200(t6)
    sd x26, 208(t6)
    sd x27, 216(t6)
    sd x28, 224(t6)
    sd x29, 232(t6)
    sd x30, 240(t6)
    sd x31, 248(t6)
    li a0, 37
    li a7, 93
    ecall
1:  j 1b

.section .text.oslab_trap_next,"ax",@progbits
.balign 4
.globl oslab_trap_next
oslab_trap_next:
    li t6, 0x30000
    li t0, 290
    li a7, 2147483647
    ecall
    addi t0, t0, 1
    sd a0, 0(t6)
    sd t0, 8(t6)
    li a0, 37
    li a7, 93
    ecall
1:  j 1b

.section .text.oslab_trap_fault,"ax",@progbits
.balign 4
.globl oslab_trap_fault
oslab_trap_fault:
    li t6, 0x30000
    li t1, 1
    sd t1, 0(t6)          /* 证明已经开始执行。 */
    ld t0, 0(zero)         /* 地址 0 没有用户映射。 */
    sd zero, 8(t6)         /* 若把缺页当成 ecall 跳过，这一格就会变。 */
    li a0, 0
    li a7, 93
    ecall
1:  j 1b

.section .text.oslab_trap_unknown,"ax",@progbits
.balign 4
.globl oslab_trap_unknown
oslab_trap_unknown:
    li t6, 0x30000
    li a7, 7
    ecall
    sd a0, 0(t6)
    addi a0, a0, 45       /* -38 + 45 = 7 */
    li a7, 93
    ecall
1:  j 1b

.section .text.oslab_trap_continuous,"ax",@progbits
.balign 4
.globl oslab_trap_continuous
oslab_trap_continuous:
    li t6, 0x30000
    li a7, 2147483647
    ecall
    sd a0, 0(t6)
    li t0, 1
    sd t0, 32(t6)
    li a7, 2147483648
    ecall
    sd a0, 8(t6)
    li t0, 2
    sd t0, 40(t6)
    li a7, 2147483649
    ecall
    sd a0, 16(t6)
    li t0, 3
    sd t0, 48(t6)
    /* 若内核只保留低 8 位，调用者就会读到 0x34。 */
    li a0, 0x1234
    li a7, 93
    ecall
1:  j 1b

.section .text.oslab_trap_timer_spin,"ax",@progbits
.balign 4
.globl oslab_trap_timer_spin
oslab_trap_timer_spin:
    li t6, 0x30000
    li t0, 20000000
    li t1, 0
    li t2, 20000000
    li s0, 0x12345
    li a1, 0x23456
1:  addi t1, t1, 1
    addi t0, t0, -1
    bnez t0, 1b
    sd t0, 0(t6)
    sd t1, 8(t6)
    sd t2, 16(t6)
    sd s0, 24(t6)
    sd a1, 32(t6)
    li a0, 0
    li a7, 93
    ecall
1:  j 1b
