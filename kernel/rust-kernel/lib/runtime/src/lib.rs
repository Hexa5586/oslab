#![no_std]
//! 启动汇编与 Rust 的交接点。这里还留了两个不会返回的等待循环，
//! 方便在调试器里区分“尚未实现”和“内核发生 panic”。

mod state;
pub use state::KernelCell;

/// 汇编按 C 调用约定进入 Rust，调用后不再接管控制流。
pub type OslabMain = unsafe extern "C" fn() -> !;

unsafe extern "C" {
    /// 启动代码准备好栈、BSS 和堆以后，调用这个入口一次。
    pub fn oslab_main() -> !;

    /// 设备树的物理地址。先映射，再检查头部和长度。
    pub static oslab_firmware_dtb_phys: usize;
}

/// 尚未实现的分支可以停在这里。`wfi` 不会打开中断，唤醒后仍回到等待循环。
#[unsafe(no_mangle)]
#[inline(never)]
pub extern "C" fn oslab_unimplemented() -> ! {
    loop {
        unsafe { core::arch::asm!("wfi", options(nomem, nostack)); }
    }
}

/// 出现不可恢复的错误时留在现场。串口能用后，可在进入本函数前输出诊断。
#[unsafe(no_mangle)]
#[inline(never)]
pub extern "C" fn oslab_kernel_panic() -> ! {
    loop {
        unsafe { core::arch::asm!("wfi", options(nomem, nostack)); }
    }
}
