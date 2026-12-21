#![no_std]
//! 仍在 S 态。换一次根表，在两个空间里读同一地址，再试一次跨页写。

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
mod physical_pages;
pub mod pages {
    include!(concat!(env!("OSLAB_TEACHING_DIR"), "/pages-rust.rs"));
}
mod sv39;
mod memory_api;
mod user_copy;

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
use core::{ffi::c_void, ptr};
use lab_api::{oslab_space_copy_in as read_bytes, oslab_space_copy_out as write_bytes};

/// 在相同地址写入两个字母，检查 `a` 和 `b` 各自读到自己的内容。
///
/// # Safety
/// 两个句柄都必须存活，并分别在 0x20000 映射独立、可读写的用户页。
unsafe fn compare_spaces(a: *mut c_void, b: *mut c_void) {
    let mut first = lab_api::OslabMapping {
        physical: 0,
        permissions: 0,
        page_bytes: 0
    };
    let mut second = first;
    unsafe {
        assert_eq!(lab_api::oslab_space_lookup(a, 0x20000, &mut first), 0);
        assert_eq!(lab_api::oslab_space_lookup(b, 0x20000, &mut second), 0);
    }
    assert_ne!(first.physical, second.physical);

    let (x, y) = (b'A', b'B');
    let (mut p, mut q) = (0u8, 0u8);
    // 两个空间都访问同一个虚拟地址，回读的字节取决于传入的空间句柄。
    let counts = unsafe {
        [
            write_bytes(a, 0x20000, (&raw const x).cast(), 1),
            write_bytes(b, 0x20000, (&raw const y).cast(), 1),
            read_bytes(a, (&raw mut p).cast(), 0x20000, 1),
            read_bytes(b, (&raw mut q).cast(), 0x20000, 1),
        ]
    };
    assert_eq!(counts, [1; 4]);
    let _ = console::oslab_println!("A 读到 {}，B 读到 {}", p as char, q as char);
    assert_eq!((p, q), (x, y));
}

/// 尝试从 0x20ffe 跨页覆盖四字节，检查失败后第一页末尾仍为 AB。
///
/// # Safety
/// `a` 必须是有效空间，首页面尾已写入 AB，第二页缺失或只读。
unsafe fn try_blocked_write(a: *mut c_void) {
    // 前两个字节落在可写页，但后两个不可写。复制失败必须保留原来的 AB。
    let rc = unsafe { write_bytes(a, 0x20ffe, b"WXYZ".as_ptr().cast(), 4) };
    assert_eq!(rc, -14);
    let mut first = [0u8; 2];
    assert_eq!(
        unsafe { read_bytes(a, first.as_mut_ptr().cast(), 0x20ffe, 2) },
        2
    );
    assert_eq!(&first, b"AB");
    let _ = console::oslab_println!(
        "跨页失败 {}，前两个字节仍是 {}{}",
        rc,
        first[0] as char,
        first[1] as char
    );
}

/// 用同一笔写入对照下一页缺失、只读、可写三种结果。
///
/// # Safety
/// `a` 必须仍可独占操作，0x20000 可写且 0x21000 未映射。返回时两页可写。
unsafe fn cross_page(a: *mut c_void) {
    unsafe {
        assert_eq!(write_bytes(a, 0x20ffe, b"AB".as_ptr().cast(), 2), 2);
        let _ = console::oslab_println!("第二页缺失");
        try_blocked_write(a);

        assert_eq!(lab_api::oslab_space_map_zeroed_range(a, 0x21000, 1, 9), 0);
        let _ = console::oslab_println!("第二页只读");
        try_blocked_write(a);

        // 撤销后页归调用者。现在用可写权限把原页再交给 A。
        let mut pa = 0;
        assert_eq!(lab_api::oslab_space_unmap(a, 0x21000, &mut pa), 0);
        assert_eq!(lab_api::oslab_space_map(a, 0x21000, pa, 11), 0);
        assert_eq!(write_bytes(a, 0x20ffe, b"WXYZ".as_ptr().cast(), 4), 4);
    }
    let mut bytes = [0u8; 4];
    assert_eq!(
        unsafe { read_bytes(a, bytes.as_mut_ptr().cast(), 0x20ffe, 4) },
        4
    );
    assert_eq!(&bytes, b"WXYZ");
    let _ = console::oslab_println!("补上可写页后读到 {}", core::str::from_utf8(&bytes).unwrap());
}

/// 建立两份地址空间，分别检查切换、相同虚拟地址的隔离和跨页复制。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_main() -> ! {
    // 先运行物理页和坏指针的内核侧检查。后面的两个空间用于观察地址翻译与权限。
    trap::install();
    assert_eq!(unsafe { crate::pages::map_pool() }, 0);
    // 下面只在单核关中断时使用两个句柄，最后都在启动页表上销毁。
    let (mut a, mut b) = (ptr::null_mut(), ptr::null_mut());
    unsafe {
        lab_api::oslab_judge_lab_4_group_physical_pages_testcase();
        // 只检查内核里的复制。还不需要 sret 或用户态 read。
        lab_api::oslab_judge_lab_4_case_vm_bad_pointer_testcase();

        assert_eq!(lab_api::oslab_space_create(&mut a), 0);
        assert_eq!(lab_api::oslab_space_create(&mut b), 0);

        // 换到 A 之后，内核栈、代码和串口仍应可用。
        assert_eq!(lab_api::oslab_space_activate(a), 0);
        uart_write("已切到 A");
        assert_eq!(lab_api::oslab_space_destroy(a), -16);
        assert_eq!(lab_api::oslab_space_activate(ptr::null_mut()), 0);
        uart_write("，回到内核根\n");

        assert_eq!(lab_api::oslab_space_map_zeroed_range(a, 0x20000, 1, 11), 0);
        assert_eq!(lab_api::oslab_space_map_zeroed_range(b, 0x20000, 1, 11), 0);
        compare_spaces(a, b);
        cross_page(a);
        assert_eq!(lab_api::oslab_space_destroy(b), 0);
        assert_eq!(lab_api::oslab_space_destroy(a), 0);
    }
    assert_eq!(trap::count(), 0);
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
