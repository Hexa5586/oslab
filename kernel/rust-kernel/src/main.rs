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

const UART: usize = platform::UART0_BASE as usize;

unsafe fn uart_read(offset: usize) -> u8 {
    unsafe { core::ptr::read_volatile((UART + offset) as *const u8) }
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_uart_put(byte: u8) {
    unsafe {
        while uart_read(5) & 0x20 == 0 { }
        core::ptr::write_volatile(UART as *mut u8, byte);
    }
}

/// 尝试接收一个字节。暂无输入时立即返回 -1。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_uart_try_get() -> i32 {
    unsafe {
        // LSR 第 0 位 DR 为 1 表示接收缓冲里有数据。
        if uart_read(5) & 0x01 == 0 {
            return -1;
        }
        // 读偏移 0 会取走排在最前面的那个字节。
        i32::from(core::ptr::read_volatile(UART as *const u8))
    }
}

/// 等最后一个字节的每一位都发送完毕再返回。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_uart_flush() {
    unsafe {
        // LSR 第 6 位 TEMT 为 1 表示发送器和移位寄存器都空了。
        while uart_read(5) & 0x40 == 0 { }
    }
}

/// 用行读取器收一整行，等回车后输出字节数和正文。
fn read_one_line() {
    let mut buf = [0u8; 64];
    // reader 借用这块缓冲区，整个循环都用同一个 reader。
    let Ok(mut reader) = console::LineReader::new(&mut buf) else {
        return;
    };
    let _ = console::write_line(format_args!("请输入一行，按回车确认："));
    console::flush();

    loop {
        match reader.poll() {
            console::LineResult::Pending => continue, // 保留半行。
            console::LineResult::Ready => {
                // 这里拿到的是切片，只包含已经读到的字节。
                let line = reader.line();
                let _ = console::write_fmt(format_args!("收到 {} 字节：", line.len()));
                for &byte in line {
                    console::put(byte);
                }
                console::put(b'\n');
            }
            other => {
                let _ = console::write_line(format_args!("读行失败，结果是 {:?}", other));
            }
        }
        console::flush();
        return;
    }
}

/// 汇编启动时已启用 Sv39，准备好内核栈和内核堆。
/// 函数签名中的 `!` 表示它不会返回给启动代码。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 先确认三个串口函数都已经实现，再调用外部测试。
    unsafe { lab_api::oslab_judge_lab_1_testcase() };
    let _ = console::write_line(format_args!("UART done"));

    console::flush(); // 等最后一个字节发完。
    let stop = sbi::oslab_sbi_system_reset(0, 0);
    // 只有关机失败才会运行到这里。
    let _ = console::write_line(format_args!("shutdown error={}", stop.error));

    runtime::oslab_unimplemented()
}
