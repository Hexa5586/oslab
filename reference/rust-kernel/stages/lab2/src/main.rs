#![no_std]
//! 传入 7 和 9，分别看看外部函数调用了几次我们的回调。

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
    /// 把 `value` 交给外部函数并返回它加 5 的结果。
    ///
    /// # Safety
    /// 实际链接的函数必须使用相同的 C 调用约定和 64 位参数、返回类型。
    fn oslab_linking_external_add(value: u64) -> u64;

    /// 外部函数以 `value + 1` 调用一次 `callback`，最后再给结果加 2。
    ///
    /// # Safety
    /// 回调必须遵守给定的 C 签名，执行期间不得跨外部调用边界展开栈。
    fn oslab_linking_external_callback(value: u64, callback: extern "C" fn(u64) -> u64) -> u64;
}

use core::sync::atomic::{AtomicUsize, Ordering::Relaxed};
/// 这一次试验已经进入回调的次数。只观察计数本身，无需靠它同步其他内存。
static CALLS: AtomicUsize = AtomicUsize::new(0);

/// 用 C 调用约定接收库已加过 1 的 `x`，累计一次回调并返回三倍的值。
extern "C" fn triple(x: u64) -> u64 {
    // 库只负责加一和最后加二。在乘三的这一步计数，才能发现库重复调用回调。
    CALLS.fetch_add(1, Relaxed);
    x * 3
}

/// 用同一个小整数 `x` 验证加法和回调。结果应为 `x + 5` 与 `(x + 1) × 3 + 2`，还要确认回调只执行一次。
fn try_input(x: u64) {
    // 把上一次输入的次数排除在外，返回以后再读取本次的计数。
    CALLS.store(0, Relaxed);
    let direct = unsafe { oslab_linking_external_add(x) };
    let back = unsafe { oslab_linking_external_callback(x, triple) };
    let calls = CALLS.load(Relaxed);
    let _ = console::oslab_println!(
        "x={} direct={} callback={} calls={}",
        x,
        direct,
        back,
        calls
    );
    assert_eq!((direct, back, calls), (x + 5, (x + 1) * 3 + 2, 1));
}

/// 分别试用外部函数、回调、固件时钟和内核堆，再进入本组测试。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 连续试两个输入可以发现回调写死了结果，或把上次的次数也算了进来。
    try_input(7);
    try_input(9);

    // 先确认 TIME 可用。约好一秒后的中断，随即把期限移到最大值。
    let time = sbi::oslab_sbi_base_probe_extension(0x54494d45);
    assert!(time.error == 0 && time.value != 0);
    let now: u64;
    unsafe { core::arch::asm!("rdtime {}", out(reg) now) };
    assert_eq!(sbi::oslab_sbi_time_set_timer(now + 10_000_000).error, 0);
    assert_eq!(sbi::oslab_sbi_time_set_timer(u64::MAX).error, 0);

    let layout = core::alloc::Layout::from_size_align(32, 16).unwrap();
    let p = heap::fallible_allocate(layout).expect("分配失败");
    // 布局保证偏移 31 在分配范围内。归还后只保留读出的值。
    let last = unsafe {
        let slot = p.as_ptr().add(31);
        slot.write_volatile(90);
        let value = slot.read_volatile();
        heap::deallocate(p, layout);
        value
    };
    let _ = console::oslab_println!("TIME available, bytes[31]={}", last);
    assert_eq!(last, 90);
    unsafe { lab_api::oslab_judge_lab_2_testcase() };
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
