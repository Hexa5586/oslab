#![no_std]
//! 启动记录打印完后，我们在内核入口请求关机。

pub use oslab_kernel_heap as heap;
pub use oslab_runtime as runtime;

/// 启动汇编的最后一条日志打印完，立即请求固件正常关机。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 两个零分别选择关机和正常原因。只有请求未生效才会继续执行下面的停机路径。
    let _ = oslab_sbi::oslab_sbi_system_reset(0, 0);
    runtime::oslab_kernel_panic()
}

/// 还没有串口驱动。遇到 panic 就请框架停机。
#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    // 这个阶段还没有串口输出路径，直接进入运行时提供的停机入口。
    runtime::oslab_kernel_panic()
}
