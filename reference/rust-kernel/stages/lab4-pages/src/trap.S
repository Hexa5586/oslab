/* 本阶段只打断 S 态。沿用当前内核栈，不必猜用户 sp 指向哪里。 */
    .section .text.oslab_trap,"ax",@progbits
    .option push
    .option norelax
    .option norvc
    .balign 4
    .globl oslab_trap_entry
    .type oslab_trap_entry,@function
    /* 32 个寄存器和 5 个双字共 296 字节，补 8 字节保持调用边界 16 字节对齐。 */
    .equ FRAME_SIZE, 304
/** @brief 本阶段只在 S 态处理中断，直接沿用当前内核栈。
 * 把保存现场的首地址放入 a0 交给分派函数，恢复后从 sepc 继续执行。
 */
oslab_trap_entry:
    addi sp, sp, -FRAME_SIZE
    /* x5 是 t0，先保存它，才能借来算出被打断时的 x2。 */
    sd t0, 40(sp)
    addi t0, sp, FRAME_SIZE
    sd t0, 16(sp)
    sd zero, 0(sp)
    sd zero, 288(sp)          /* 下一阶段用这一格记内核栈顶。 */

    /* .irp 让汇编器逐个代入编号。x2、x5 在上面单独保存过。 */
    .irp n,1,3,4,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        sd x\n, (\n * 8)(sp)
    .endr
    /* 按帧的字段顺序保存状态、返回地址、原因和附加信息。出错时可以用 sepc 定位指令。 */
    csrr t0, sstatus
    sd t0, 256(sp)
    csrr t0, sepc
    sd t0, 264(sp)
    csrr t0, scause
    sd t0, 272(sp)
    csrr t0, stval
    sd t0, 280(sp)

    mv a0, sp
    call oslab_trap_dispatch

    /* scause、stval 供处理时查询，返回只需要状态和执行位置。 */
    ld t0, 256(sp)
    csrw sstatus, t0
    ld t0, 264(sp)
    csrw sepc, t0
    .irp n,1,3,4,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        ld x\n, (\n * 8)(sp)
    .endr
    ld t0, 40(sp)
    ld sp, 16(sp)             /* 再早一步，就失去了这张帧的基址。 */
    sret
    .size oslab_trap_entry, .-oslab_trap_entry
    .option pop
    .section .note.GNU-stack,"",@progbits
