#![no_std]
//! 启动汇编与 Rust 的交接点。这里还留了两个不会返回的等待循环，
//! 方便在调试器里区分“尚未实现”和“内核发生 panic”。

mod state;
pub use state::KernelCell;

/// 汇编按 C 调用约定进入 Rust，调用后不再接管控制流。
/// 入口不收参数，返回类型 `!` 表示不会返回。调用方要满足与 `oslab_main` 相同的启动条件。
pub type OslabMain = unsafe extern "C" fn() -> !;

unsafe extern "C" {
    /// 启动代码准备好栈、BSS 和堆以后，调用这个入口一次。
    /// 进入后由内核负责接下来的控制流，不会返回汇编。
    ///
    /// # Safety
    /// 单 hart 在 S 态调用，保持高半区代码、数据和内核栈映射有效，不能重复进入。
    pub fn oslab_main() -> !;

    /// 设备树的物理地址。先映射，再检查头部和长度。
    /// 取到的是固件传入的地址数值，不能直接当作当前页表中的可解引用指针。
    pub static oslab_firmware_dtb_phys: usize;
}

/// 尚未实现的分支可以停在这里。`wfi` 不会打开中断，唤醒后仍回到等待循环。
/// 不接收参数也不返回。保留独立的函数符号，便于辨认停在未完成路径的现场。
#[unsafe(no_mangle)]
#[inline(never)]
pub extern "C" fn oslab_unimplemented() -> ! {
    loop {
        // 即使等待指令因中断或其他原因结束，也只会再次等待，不能继续执行未完成的路径。
        unsafe { core::arch::asm!("wfi", options(nomem, nostack)); }
    }
}

/// 出现不可恢复的错误时留在现场。串口能用后，可在进入本函数前输出诊断。
/// 进入后不会返回，调用者须在此之前完成所有还能执行的错误处理。
#[unsafe(no_mangle)]
#[inline(never)]
pub extern "C" fn oslab_kernel_panic() -> ! {
    loop {
        // 唤醒后仍停留在 panic 现场，不恢复发生故障时的执行流。
        unsafe { core::arch::asm!("wfi", options(nomem, nostack)); }
    }
}
