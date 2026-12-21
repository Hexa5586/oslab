/** @file
 * @brief 从一次内核调用进入用户态，退出或发生故障时回到调用处。
 */
    .section .text.oslab_raw_user_run,"ax",@progbits
    .option push
    .option norvc
    .option norelax
    .balign 4
    .globl oslab_raw_user_run
    .type oslab_raw_user_run,@function
/** @brief 保存调用者并通过 sret 进入一段用户代码，退出或故障后从 resume 返回。
 * a0 为目标 satp，a1 为用户入口，a2 为用户 sp，a3 为下次陷入使用的内核栈顶。
 * a4 指向可写的内核现场。a5 指向用户栈上的 argv，转交给用户 a1。
 */
oslab_raw_user_run:
    /* a4 指向本次调用的保存区。下次陷入时，用户寄存器会存到另一张栈上。 */
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
        sd x\n, (\n * 8)(a4)
    .endr
    .irp n,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        sd x\n, (\n * 8)(a4)
    .endr
    /* 旧 sstatus、旧 satp 各占八字节，紧接在 32 个寄存器之后。换根前先关 S 态中断。 */
    csrrci t0, sstatus, 2
    sd t0, 256(a4)
    csrr t0, satp
    sd t0, 264(a4)

    /* 仅在换根时清除旧翻译。即使沿用原根，刚写入的指令也要对取指可见。 */
    beq t0, a0, .Lsame_root
    csrw satp, a0
    sfence.vma
.Lsame_root:
    fence.i
    csrw sepc, a1
    csrw sscratch, a3
    /* 清 SPP 让 sret 进入 U 态，置 SPIE 让返回后恢复中断使能。 */
    li t0, 0x100
    csrc sstatus, t0
    li t0, 0x20
    csrs sstatus, t0

    /* ELF 任务的 argc 为 0，argv 由 S 态调用者传入 a5。清掉其余内核地址。 */
    mv sp, a2
    mv a1, a5
    .irp n,1,3,4,5,6,7,8,9,10,12,13,14,15
        mv x\n, zero
    .endr
    .irp n,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        mv x\n, zero
    .endr
    sret

    .globl oslab_raw_user_resume
/** @brief 完成处理将 sepc 改到这里。sret 已回到 S 态，接下来用恢复的 ra 返回原调用者。
 */
oslab_raw_user_resume:
    /* 陷阱出口已恢复内核栈和 ra，a0 带回这次运行的结果。 */
    ret
    .size oslab_raw_user_run, .-oslab_raw_user_run
    .option pop
    .section .note.GNU-stack,"",@progbits
