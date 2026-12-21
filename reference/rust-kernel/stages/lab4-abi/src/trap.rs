//! 一次陷阱可能来自正在运行的任务，也可能来自内核单独执行的用户程序。先看谁正在用这张栈。

use core::arch::global_asm;

global_asm!(include_str!("trap.S"));

/// 汇编在内核栈上留出 304 字节。37 个双字占 296 字节，尾部再补 8 字节以保持 16 字节对齐。
#[repr(C, align(16))]
pub struct TrapFrame {
    /// 通用寄存器 `x[n]` 位于偏移 8n。sp 是 x2，t0 是 x5。
    pub x: [usize; 32],
    /// 偏移 256。第 8 位 SPP 记录陷入前的特权级，1 为 S 态，0 为 U 态。
    pub sstatus: usize,
    /// 偏移 264。`sret` 要恢复的指令地址，处理时钟中断时保持原值。
    pub sepc: usize,
    /// 偏移 272。最高位为 1 表示中断，为 0 表示同步异常。其余位给出原因码。
    pub scause: usize,
    /// 偏移 280。与异常有关的附加信息，例如发生缺页的虚拟地址。
    pub stval: usize,
    /// 偏移 288。返回 U 态前写入 `sscratch` 的内核栈顶。返回 S 态时为零。
    pub kernel_sp: usize,
}

/// 编译期与 `trap.S` 中的存取位置逐一核对。调换两个字段，帧的总大小也可能保持不变。
const _: () = {
    assert!(size_of::<TrapFrame>() == 304);
    assert!(core::mem::offset_of!(TrapFrame, sstatus) == 256);
    assert!(core::mem::offset_of!(TrapFrame, sepc) == 264);
    assert!(core::mem::offset_of!(TrapFrame, scause) == 272);
    assert!(core::mem::offset_of!(TrapFrame, stval) == 280);
    assert!(core::mem::offset_of!(TrapFrame, kernel_sp) == 288);
};

unsafe extern "C" {
    /// 写入 `stvec` 的汇编入口。它保存寄存器，调用分派函数，再从陷阱帧恢复并执行 `sret`。
    ///
    /// # Safety
    /// 只供硬件陷入时跳转，需要有效的内核栈和与当前特权级相符的 `sscratch`。
    pub fn oslab_trap_entry();
}

/// 内核正在用自己的栈，令 sscratch 为零。进入 U 态以前才把内核栈顶填进去。
pub fn install() {
    unsafe {
        // 入口按 4 字节对齐，低两位为 0，表示所有陷阱从同一个地址开始。
        core::arch::asm!("csrw stvec, {0}", in(reg) oslab_trap_entry as *const () as usize, options(nostack));
        core::arch::asm!("csrw sscratch, zero", options(nostack));
    }
}

/// 按 `frame` 中的原因和原特权级分派。时钟可能打断任意指令，只有用户 ecall 要越过四字节。
/// 用户同步异常只结束当前任务，无法处理的陷阱则报告现场并关机。
#[unsafe(no_mangle)]
extern "C" fn oslab_trap_dispatch(frame: &mut TrapFrame) {
    // 先检查是否由内核直接进入了用户态。
    if crate::user_entry::handle(frame) {
        return;
    }
    // 第二个数是 SPP。为 0 表示陷入前在 U 态。
    match (frame.scause, frame.sstatus & 0x100) {
        // 最高位标明中断，编号 5 表示 S 态时钟。调度器空闲等待时也可被它唤醒。
        (cause, _) if cause == ((1usize << 63) | 5) => crate::sleep::timer(),
        (8, 0) => crate::syscall::dispatch(frame),
        // 最高位为零且来自用户态。保留原因码的低八位，交给 join 区分不同异常。
        (cause, 0) if cause & (1usize << 63) == 0 => {
            crate::diagnostic::report(frame);
            crate::task::exit_current_with_task_trap(128 + (cause & 255) as i32)
        }
        _ => {
            crate::diagnostic::report(frame);
            crate::shutdown()
        }
    }
}

/// 汇编恢复 `frame` 前检查是否需要轮换任务。同步执行的用户程序有自己的返回路径，不参加轮转。
#[unsafe(no_mangle)]
extern "C" fn oslab_pre_user_return(frame: &mut TrapFrame) {
    // 同步调用已改写过的帧可能正准备回到内核的 ret。
    if !crate::user_entry::running() {
        crate::sleep::before_user_return(frame);
    }
}
