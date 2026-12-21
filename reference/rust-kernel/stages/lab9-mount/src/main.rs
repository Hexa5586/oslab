#![no_std]
//! 先在内核里找到 cat 的前四个字节，再试 26 次换根。

extern crate alloc;

use core::panic::PanicInfo;
pub use oslab_abi as abi;
pub use oslab_console as console;
pub use oslab_kernel_heap as heap;
pub use oslab_runtime as runtime;
pub use oslab_sbi as sbi;

mod argv_stack;
mod diagnostic;
mod elf_loader;
mod elf_validate;
mod kernel_api;
mod minifs;
mod minifs_user;
mod mq;
mod physical_pages;
pub mod pages {
    include!(concat!(env!("OSLAB_TEACHING_DIR"), "/pages-rust.rs"));
}
mod sleep;
mod stdio;
mod sv39;
mod memory_api;
mod syscall;
mod task;
mod time;
mod trap;
mod uart;
mod user_brk;
mod user_copy;
mod user_entry;
#[path = "../../../lib/lab_api.rs"]
pub mod lab_api;
#[path = "../../../config/platform.rs"]
pub mod platform;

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

unsafe extern "C" {
    /// 链接脚本标出的课程内存盘首字节。挂载期间由文件系统独占这片内存。
    static mut __ramdisk_start: u8;
    /// 有效镜像的尾后地址，不包括内存盘预留区中尚未使用的部分。
    static __ramdisk_used_end: u8;
}

/// 按链接脚本给出的有效长度挂载，成功返回 0。长度计算失败或镜像非法返回 -22。
fn mount_course() -> i32 {
    let start = &raw mut __ramdisk_start;
    let end = &raw const __ramdisk_used_end as usize;
    // 先做受检减法，防止颠倒的地址变成一个巨大的无符号长度。
    let Some(len) = end.checked_sub(start as usize) else {
        return -22;
    };
    unsafe { lab_api::oslab_minifs_mount(start.cast(), len as u64) }
}

/// 查目录中的 `cat`，打印返回码和文件长度。若有足够数据，再在本次挂载期间读出 ELF 的前四字节。
fn show_cat() {
    let mut p: *const u8 = core::ptr::null();
    let mut n = 0u64;
    let rc = unsafe {
        lab_api::oslab_minifs_lookup(b"cat".as_ptr(), 3, &mut p, &mut n)
    };
    let _ = console::oslab_println!("cat lookup={} bytes={}", rc, n);
    // 确认借到的区域至少覆盖四字节，才能临时构造切片。
    if rc == 0 && !p.is_null() && n >= 4 {
        let b = unsafe { core::slice::from_raw_parts(p, 4) };
        let _ = console::oslab_println!(
            "{:x} {:x} {:x} {:x}", b[0], b[1], b[2], b[3]
        );
    }
}

/// 借用课程内存盘，查出 cat 的前四个字节，再单独测试挂载和换根。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 这一步只从内核查目录。查到的指针借自镜像，必须在卸载前读完。
    trap::install();
    assert_eq!(unsafe { crate::pages::map_pool() }, 0);
    sleep::start_production_preemption();
    let rc = mount_course();
    let _ = console::oslab_println!("mount={}", rc);
    if rc == 0 {
        show_cat();
        let rc = unsafe { lab_api::oslab_minifs_unmount() };
        let _ = console::oslab_println!("unmount={}", rc);
        assert_eq!(rc, 0);
    }
    assert_eq!(rc, 0);
    unsafe { lab_api::oslab_judge_lab_9_group_mount_testcase() };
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
