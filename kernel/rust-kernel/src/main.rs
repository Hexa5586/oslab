#![no_std]
//! 启动汇编把处理器交给我们的第一段 Rust 代码。

// 在其他模块里可以用 crate::sbi 等名字调用这些库。
pub use oslab_abi as abi;
pub use oslab_console as console;
pub use oslab_kernel_heap as heap;
pub use oslab_runtime as runtime;
pub use oslab_sbi as sbi;

#[path = "../config/platform.rs"]
pub mod platform;
#[path = "../lib/lab_api.rs"]
pub mod lab_api;

// 目前还没有串口驱动。实验一之后，可以在等待前打印 _info 帮助排错。
#[panic_handler]
fn panic(_info: &core::panic::PanicInfo<'_>) -> ! {
    runtime::oslab_kernel_panic()
}

/// 汇编启动时已启用 Sv39，准备好内核栈和内核堆。
/// 函数签名中的 `!` 表示它不会返回给启动代码。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 实验一在等待前用串口打印 Hello,World!
    runtime::oslab_unimplemented()
}
