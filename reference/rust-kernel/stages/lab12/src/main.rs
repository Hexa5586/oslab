#![no_std]
//! 把键盘和显示接好，再从 shell 启动 mGBA。

extern crate alloc;

use core::panic::PanicInfo;
pub use oslab_abi as abi;
pub use oslab_console as console;
pub use oslab_kernel_heap as heap;
pub use oslab_runtime as runtime;
pub use oslab_sbi as sbi;

mod argv_stack;
mod devices;
mod diagnostic;
mod display_submit;
mod dma;
mod elf_loader;
mod elf_validate;
mod graphics_api;
#[path = "../../../lib/virtio/kernel_hal.rs"]
mod graphics_hal;
oslab_virtio_gpu::kernel_session!(gpu_session, crate::graphics_hal::KernelHal);
mod input;
mod kernel_api;
mod minifs;
mod minifs_user;
mod mq;
mod physical_pages;
pub mod pages {
    include!(concat!(env!("OSLAB_TEACHING_DIR"), "/pages-rust.rs"));
}
mod resources;
mod sleep;
mod spawn;
mod stdio;
mod sv39;
mod memory_api;
mod syscall;
mod task;
mod teaching {
    include!(concat!(env!("OSLAB_TEACHING_DIR"), "/kernel-rust.rs"));
}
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

/// 接入显卡和键盘，检查图形与按键，最后给交互程序重新准备显示服务。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 先把设备窗口加入内核页表。寄存器可读以后，驱动才能向设备提交队列。
    trap::install();
    assert_eq!(unsafe { crate::pages::map_pool() }, 0);
    devices::discover().expect("映射 Virtio 设备窗口");
    sleep::start_production_preemption();
    // 单独调用文件扩展组。实验九的基础入口只检查挂载和整文件操作。
    unsafe { lab_api::oslab_judge_lab_9_group_extensions_testcase() };
    input::init();
    unsafe { lab_api::oslab_judge_lab_12_testcase() };
    resources::mount_course();
    // 测试已经结束。用普通的文件调用把 play 放进本次开机的镜像。
    if unsafe { teaching::run("install-play") }.is_err() {
        uart_write("没能装入 play，仍可以使用 shell 的其他命令。\n");
    }
    stdio::set_stdin_owner(0).expect("撤销原来的前台指定");
    display_submit::init();
    uart_write(
        "[实验十二] 出现 shell 提示符后可输入 mgba pokemon.gba --frames 50，回到 shell 后输入 exit 关机。\n"
    );
    uart_write("OSLAB_REFERENCE_KERNEL_READY\n");
    resources::run_shell()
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
