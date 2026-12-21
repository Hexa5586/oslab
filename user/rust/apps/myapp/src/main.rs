// SPDX-License-Identifier: MIT
#![no_std]
#![no_main]
use oslab_app::{argv_bytes, write_all};

fn app_main(argc: usize, argv: *const *const u8) -> i32 {
    // 入口保证参数表在程序退出前有效。第 0 项是命令名，第 1 项才是名字。
    let name = unsafe { argv_bytes(argc, argv, 1) }.unwrap_or(b"world");
    if write_all(b"Hello, ") && write_all(name) && write_all(b"!\n") { 0 } else { 1 }
}

oslab_app::rust_app_entry!(app_main);

#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(99) }
}
