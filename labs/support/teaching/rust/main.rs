#![no_std]
#![no_main]
// 普通write/exit只依赖我们的用户进入、ELF、基本任务和系统调用。
use oslab_syscall::{oslab_rust_sys_exit as exit, oslab_rust_sys_write as write};
static MESSAGE: &[u8] = "Hello, world! 来自 Rust 用户程序\n".as_bytes();
// 与C示例相同，普通全局变量位于可写段，装载器负责其BSS初值。
static mut GREETINGS: usize = 0;

#[unsafe(no_mangle)]
pub extern "C" fn _start() -> ! {
    unsafe {
        let count = core::ptr::read_volatile(&raw const GREETINGS);
        core::ptr::write_volatile(&raw mut GREETINGS, count + 1);
        let written = write(1, MESSAGE.as_ptr(), MESSAGE.len() as u64);
        exit(if written == MESSAGE.len() as i64 { 0 } else { 1 })
    }
}

#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { exit(1) }
}
