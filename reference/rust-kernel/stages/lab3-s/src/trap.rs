//! 时钟打断 S 态的代码。我们只改计数和下一次中断的时刻，sepc 留给 sret 原样用。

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
    /// 偏移 288。这里仅在 S 态执行，汇编将这一格置零。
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
    /// 只供硬件陷入时跳转，需要有效的内核栈。
    pub fn oslab_trap_entry();
}

/// stvec 指向汇编入口。先在这里装好入口，再打开时钟中断。
pub fn install() {
    unsafe {
        // 入口按 4 字节对齐，低两位为 0，表示所有陷阱从同一个地址开始。
        core::arch::asm!("csrw stvec, {}", in(reg) oslab_trap_entry as *const () as usize);
    }
}

use core::sync::atomic::{AtomicUsize, Ordering::Relaxed};
/// 自启动以来已经处理的 S 态时钟中断次数。主循环只读，分派函数负责递增。
static TICKS: AtomicUsize = AtomicUsize::new(0);

/// 返回已处理的中断次数。主循环读取期间，中断随时可能更新下一次读到的值。
pub fn count() -> usize {
    // 主循环只观察计数本身，无须通过这个值同步其他内存，因此使用 Relaxed。
    TICKS.load(Relaxed)
}

/// 读取硬件 `time` 计数器，返回绝对拍数。平台每毫秒走 10000 拍，与中断次数分别计数。
pub fn now() -> u64 {
    let value: u64;
    // 一条 rdtime 就能读到完整的 64 位计数，无须等待中断。
    unsafe { core::arch::asm!("rdtime {}", out(reg) value) };
    value
}

/// 检查 `frame` 是否记录了 S 态时钟中断，更新计数并设置下一次中断，保留原 sepc。
/// 收到其他陷阱或固件设置失败时断言会停止本次练习。
#[unsafe(no_mangle)]
extern "C" fn oslab_trap_dispatch(frame: &mut TrapFrame) {
    assert_ne!(frame.sstatus & 0x100, 0);
    assert_eq!(frame.scause, (1usize << 63) | 5);
    // fetch_add 返回旧值。加一得到本次序号，前两次约 1 毫秒后再来，第 3 次推至最大值。
    let ticks = TICKS.fetch_add(1, Relaxed) + 1;
    let next = if ticks < 3 { now() + 10_000 } else { u64::MAX };
    assert_eq!(crate::sbi::oslab_sbi_time_set_timer(next).error, 0);
}
