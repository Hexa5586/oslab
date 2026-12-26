    .section .text.trap,"ax"
    .balign 4                     # Direct 入口的低两位必须是 0。
    .globl trap_entry
trap_entry:
    csrrw sp, sscratch, sp        # 把用户 sp 换成陷阱栈顶。
    beqz  sp, .Lfrom_s            # 交换后才看 sp，零表示来自 S。
    addi  sp, sp, -304            # 来自 U：在陷阱栈上留出整帧。
    sd    t0, 40(sp)              # 借用 t0 之前保住原值。
    csrr  t0, sscratch
    sd    t0, 16(sp)              # 保存原用户 sp，即使它是 0。
    csrw  sscratch, zero          # 以后在内核陷入，走 S 态分支。
    addi  t0, sp, 304
    sd    t0, 288(sp)             # 记住这次使用的陷阱栈顶。
    j     .Lcommon

.Lfrom_s:
    csrrw sp, sscratch, sp        # 再交换一次，回到旧的内核栈。
    addi  sp, sp, -304            # 留出整帧。
    sd    t0, 40(sp)              # 先保存被打断代码的 t0。
    addi  t0, sp, 304
    sd    t0, 16(sp)              # 保存减法之前的 sp。
    sd    zero, 288(sp)           # 来自内核时 kernel_sp 为 0。

.Lcommon:
    sd    zero, 0(sp)             # 给 x0 留格。
    .irp n,1,3,4,6,7,8,9,10,11,12,13,14,15,16,17
        sd x\n, (\n * 8)(sp)      # 跳过已保存的 x2 和 x5。
    .endr
    .irp n,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        sd x\n, (\n * 8)(sp)
    .endr

    csrr  t0, sstatus
    sd    t0, 256(sp)             # 32 个整数寄存器共占 256 字节。
    csrr  t0, sepc
    sd    t0, 264(sp)
    csrr  t0, scause
    sd    t0, 272(sp)
    csrr  t0, stval
    sd    t0, 280(sp)

    .option push
    .option norelax
    lla   gp, __global_pointer$   # 恢复内核使用的 gp。
    .option pop
    mv    tp, zero                # 内核不使用 tp。

    mv    a0, sp                  # 把帧地址作为第一个参数。
    call  dispatch
    mv    a0, sp
    call  pre_user_return         # 返回用户程序前检查是否需要抢占。

    ld    t0, 256(sp)
    csrw  sstatus, t0             # 恢复返回所需状态。
    ld    t0, 264(sp)
    csrw  sepc, t0
    ld    t0, 288(sp)
    csrw  sscratch, t0            # 回 U 时恢复陷阱栈顶，回 S 时为 0。

    .irp n,1,3,4,6,7,8,9,10,11,12,13,14,15,16,17
        ld x\n, (\n * 8)(sp)
    .endr
    .irp n,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        ld x\n, (\n * 8)(sp)
    .endr

    ld    t0, 40(sp)              # t0 已经用完，换回原值。
    ld    sp, 16(sp)              # 最后一次用当前 sp 寻址。
    sret                          # 回到 sepc。


# enter_user: 为后续 oslab_space_execute 提供进入用户态和返回内核的汇编通道

    .globl enter_user
enter_user:
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
        sd x\n, (\n * 8)(a4)      # 保存内核调用者的 32 个通用寄存器。
    .endr
    .irp n,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        sd x\n, (\n * 8)(a4)
    .endr

    csrrci t0, sstatus, 2         # 保存旧 sstatus，同时清除 SIE。
    sd     t0, 256(a4)
    csrr   t0, satp
    sd     t0, 264(a4)            # 保存原来的页表根。
    beq    t0, a0, .Lready        # 根相同则不重复刷新翻译。
    csrw   satp, a0
    sfence.vma                    # 换根后同步地址翻译。
.Lready:
    fence.i                       # 保证刚写入页的指令能被取到。

    csrw sepc, a1                 # 第一条用户指令地址。
    csrw sscratch, a3             # 下次从 U 陷入时使用的陷阱栈顶。

    li   t0, 0x100
    csrc sstatus, t0              # 清除 SPP，使 sret 返回 U 态。
    li   t0, 0x20
    csrs sstatus, t0              # 置位 SPIE。

    mv   sp, a2                   # 切换为用户栈顶。
    mv   a1, a5                   # a5 保存 argv，转交给用户 a1。

    .irp n,1,3,4,5,6,7,8,9,10,12,13,14,15
        mv x\n, zero              # 保留刚设好的 a1，其余清零。
    .endr
    
    .irp n,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        mv x\n, zero
    .endr

    sret

    .globl resume
resume:
    ret                           # 恢复内核现场后按 ra 返回调用处。
    
    .globl switch_context
switch_context:
    sd ra, 0(a0)
    sd sp, 8(a0)
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11
        sd s\n, ((\n + 2) * 8)(a0)
    .endr
    ld ra, 0(a1)
    ld sp, 8(a1)
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11
        ld s\n, ((\n + 2) * 8)(a1)
    .endr
    ret
    
    .globl task_enter_user
task_enter_user:
    # a0 = satp, a1 = entry, a2 = user sp, a3 = trap stack top, a4 = argc
    csrrci t0, sstatus, 2
    csrr   t1, satp
    beq    t1, a0, .Ltask_ready
    csrw   satp, a0
    sfence.vma
.Ltask_ready:
    fence.i
    csrw   sepc, a1
    csrw   sscratch, a3

    li     t0, 0x100
    csrc   sstatus, t0
    li     t0, 0x20
    csrs   sstatus, t0

    addi   t1, a2, 8              # argv 指针放在栈顶 argc 的后面 8 字节
    mv     sp, a2
    mv     a1, t1
    mv     a0, a4                 # 用户程序的 a0 是参数个数

    # 保留 a0（x10）和 a1（x11），其余寄存器清零。
    .irp n,1,3,4,5,6,7,8,9,12,13,14,15
        mv x\n, zero
    .endr

    .irp n,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        mv x\n, zero
    .endr

    sret
