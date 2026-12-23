    .section .text.trap,"ax"
    .balign 4                 # Direct 入口的低两位必须是 0。
    .globl trap_entry
trap_entry:
    addi sp, sp, -304         # 留出整帧，sp 仍按 16 字节对齐。
    sd   t0, 40(sp)           # 先保存被打断代码的 t0。
    addi t0, sp, 304          # 现在才能用 t0 算出原栈顶。
    sd   t0, 16(sp)           # x2 保存减法之前的 sp。
    sd   zero, 0(sp)          # 给 x0 留格，偏移就和编号对齐。

    .irp n,1,3,4,6,7,8,9,10,11,12,13,14,15,16,17
        sd x\n, (\n * 8)(sp)  # 跳过已保存的 x2 和 x5。
    .endr
    .irp n,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        sd x\n, (\n * 8)(sp)  # 同样的规则一直用到 x31。
    .endr

    csrr t0, sstatus
    sd   t0, 256(sp)          # 32 个整数寄存器共占 256 字节。
    csrr t0, sepc
    sd   t0, 264(sp)          # 原计算从这里接着走。
    csrr t0, scause
    sd   t0, 272(sp)          # 留下中断位和原因号。
    csrr t0, stval
    sd   t0, 280(sp)
    sd   zero, 288(sp)        # 这次来自内核，没换用户栈。
    mv   a0, sp               # 把这帧的地址当作第一个参数。
    call dispatch             # 原来的 ra 必须已经存好。

    ld   t0, 256(sp)
    csrw sstatus, t0          # 从帧里恢复返回所需的状态。
    ld   t0, 264(sp)
    csrw sepc, t0             # 用处理函数留下的地址。

    .irp n,1,3,4,6,7,8,9,10,11,12,13,14,15,16,17
        ld x\n, (\n * 8)(sp)
    .endr
    .irp n,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        ld x\n, (\n * 8)(sp)
    .endr

    ld   t0, 40(sp)           # t0 已经用完，换回原值。
    ld   sp, 16(sp)           # 最后一次用当前 sp 寻址。
    sret                      # 回到 sepc，不能用普通的 ret。
