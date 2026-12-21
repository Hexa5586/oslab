#![no_std]
//! 在 S 态打断一个循环三次。开中断前先装好陷阱入口。

extern crate alloc;

use core::panic::PanicInfo;
pub use oslab_abi as abi;
pub use oslab_console as console;
pub use oslab_kernel_heap as heap;
pub use oslab_runtime as runtime;
pub use oslab_sbi as sbi;

mod diagnostic;
#[path = "../../../lib/lab_api.rs"]
pub mod lab_api;
#[path = "../../../config/platform.rs"]
pub mod platform;
mod uart;
mod trap;

/// 把 `text` 的 UTF-8 字节依次送往串口。一个汉字可以占多个字节，函数不会自动换行。
fn uart_write(text: &str) {
    // 用字节切片保留 UTF-8 的原始编码，串口无需识别字符边界。
    uart::write(text.as_bytes());
}

/// 等串口移出最后一个字节，保证紧接着关机也不会丢掉尾部日志。
fn uart_flush() {
    // 等待的是发送线路完全空闲，而非刚好又能写入一个字节。
    uart::flush();
}

/// 先排空输出再请固件关机。只有请求失败才会继续打印错误号的绝对值，并进入停机路径。
fn shutdown() -> ! {
    uart_flush();
    // 请求正常关机。能执行到下一行说明固件已经返回，下面保留错误码供排查。
    let result = sbi::oslab_sbi_system_reset(0, 0);
    uart_write("OSLAB_SHUTDOWN_RETURNED error=");
    diagnostic::decimal(result.error.unsigned_abs());
    uart_write("\n");
    uart_flush();
    runtime::oslab_kernel_panic()
}

/// 只在 S 态观察三次时钟中断，结束时恢复原有的使能状态。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 先保存并关闭中断，装好陷阱入口和定时器后再打开，避免第一拍落到旧入口。
    let old_status: usize;
    let old_sie: usize;
    unsafe {
        core::arch::asm!("csrrci {}, sstatus, 2", "csrr {}, sie",
                         out(reg) old_status, out(reg) old_sie)
    };
    trap::install();
    let _ = console::oslab_println!("before: ticks={}", trap::count());
    // 10 MHz 下，一万拍是一毫秒。一秒后仍没数到三也要退出，留下读数。
    let start = trap::now();
    assert_eq!(sbi::oslab_sbi_time_set_timer(start + 10_000).error, 0);
    unsafe { core::arch::asm!("csrw sie, {}", "csrsi sstatus, 2", in(reg) 32usize) };
    while trap::count() < 3 && trap::now().wrapping_sub(start) < 10_000_000 {
        core::hint::spin_loop();
    }
    unsafe { core::arch::asm!("csrci sstatus, 2") };
    assert_eq!(sbi::oslab_sbi_time_set_timer(u64::MAX).error, 0);
    unsafe {
        core::arch::asm!("csrw sie, {}", in(reg) old_sie);
        if old_status & 2 != 0 {
            core::arch::asm!("csrsi sstatus, 2");
        }
    }
    let _ = console::oslab_println!("after: ticks={}", trap::count());
    shutdown()
}

/// 给 C 接口发送一个原始字节 `byte`。等到串口能接收再写，不负责补换行。
#[unsafe(no_mangle)]
extern "C" fn oslab_uart_put(byte: u8) {
    // C 已把参数缩到一个字节，这里不用字符转换，也不添加行尾。
    uart::put(byte);
}

/// 把一次试读换成 C 接口的整数结果。有数据时返回 0 至 255，否则返回 -1。
/// 收到零字节时是 `Some(0)`，不能和无输入的 `None` 混在一起。
#[unsafe(no_mangle)]
extern "C" fn oslab_uart_try_get() -> i32 {
    // 先把无符号字节扩成 i32，再给 None 留出负值，0xff 就不会误报成无输入。
    uart::try_get().map(i32::from).unwrap_or(-1)
}

/// 供 C 调用者等待串口排空。保持寄存器空时最后几位可能还在线路上。
#[unsafe(no_mangle)]
extern "C" fn oslab_uart_flush() {
    // 复用同一份线路状态检查，C 和 Rust 调用者都要等最后一位移出。
    uart::flush();
}

/// 不可恢复的错误会到这里。若 `info` 带有源码位置，先打印文件和行号，再关机。
/// 打印路径不依赖用户态任务，以便在调度器还没有启动时也能报告故障。
#[panic_handler]
fn panic(info: &PanicInfo) -> ! {
    uart_write("OSLAB_REFERENCE_KERNEL_PANIC");
    // 并非每条 panic 信息都带源码位置。没有位置时仍输出标记，继续关机。
    if let Some(location) = info.location() {
        uart_write(" at=");
        uart_write(location.file());
        uart_write(":");
        diagnostic::decimal(location.line() as usize);
    }
    uart_write("\n");
    shutdown()
}
