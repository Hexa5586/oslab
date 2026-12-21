/** @file
 * @brief 保存被打断时的现场，调用分派函数，再按帧中指定的位置返回。
 */
    .section .text.oslab_trap,"ax",@progbits
    .option push
    .option norelax
    .option norvc
    .balign 4
    .globl oslab_trap_entry
    .type oslab_trap_entry,@function
    /* 32 个寄存器加 5 个双字，再补 8 字节让栈按 16 字节对齐。 */
    .equ FRAME_SIZE, 304
/** @brief 处理器已写入陷阱原因和返回地址，还没有替我们换栈、保存通用寄存器。
 * sscratch 为零表示从 S 态陷入，否则是为用户程序预留的内核栈顶。
 * 分派函数通过修改帧决定下一条指令在哪里执行，最终由 sret 恢复。
 */
oslab_trap_entry:
    csrrw sp, sscratch, sp
    beqz sp, .Lsupervisor_origin

    /* 从 U 态来。sp 已经换成内核栈顶，原来的用户 sp 暂存在 sscratch。 */
    addi sp, sp, -FRAME_SIZE
    sd t0, 40(sp)
    csrr t0, sscratch
    sd t0, 16(sp)
    csrw sscratch, zero
    addi t0, sp, FRAME_SIZE
    sd t0, 288(sp)
    j .Lsave_common

.Lsupervisor_origin:
    /* 从 S 态来。先换回被打断的内核栈，sscratch 重新变成零。 */
    csrrw sp, sscratch, sp
    addi sp, sp, -FRAME_SIZE
    sd t0, 40(sp)
    addi t0, sp, FRAME_SIZE
    sd t0, 16(sp)
    sd zero, 288(sp)

.Lsave_common:
    /* x2 和 x5 已经保存，其余寄存器仍按编号占用第 n 格。 */
    sd zero, 0(sp)
    .irp n,1,3,4,6,7,8,9,10,11,12,13,14,15,16,17
        sd x\n, (\n * 8)(sp)
    .endr
    .irp n,18,19,20,21,22,23,24,25,26,27,28,29,30,31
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

    /* 用户 gp、tp 已入帧。内核使用与 boot/start.S 相同的初值。 */
    lla gp, __global_pointer$
    mv tp, zero
    mv a0, sp
    call oslab_trap_dispatch
    /* 前一次调用可改写 a0。再次传入帧地址，在恢复寄存器前处理待执行的调度。 */
    mv a0, sp
    call oslab_pre_user_return

    /* 系统调用可能改过 a0、sepc，结束执行还可能把整帧换成内核现场。 */
    ld t0, 256(sp)
    csrw sstatus, t0
    ld t0, 264(sp)
    csrw sepc, t0
    ld t0, 288(sp)
    csrw sscratch, t0
    .irp n,1,3,4,6,7,8,9,10,11,12,13,14,15,16,17
        ld x\n, (\n * 8)(sp)
    .endr
    .irp n,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        ld x\n, (\n * 8)(sp)
    .endr
    ld t0, 40(sp)
    /* sp 一直是帧的基址。要等最后一个临时寄存器读完，才能把它换回目标栈。 */
    ld sp, 16(sp)
    sret
    .size oslab_trap_entry, .-oslab_trap_entry
    .option pop
    .section .note.GNU-stack,"",@progbits
