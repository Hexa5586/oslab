// SPDX-License-Identifier: MIT
#![no_std]
#![no_main]
use oslab_app::{abi, argv_bytes, file_create, file_write, write_all};

/// myapp Hi 把 Hi 原样写入新文件 notes。返回 2 表示用法有误，1 表示操作失败。
fn app_main(argc: usize, argv: *const *const u8) -> i32 {
    // 启动时传入的参数表始终可读。只借用第 1 项，不改写它。
    let word = unsafe { argv_bytes(argc, argv, 1) };
    let (2, Some(word)) = (argc, word) else {
        write_all(b"usage: myapp WORD\n");
        return 2;
    };

    // 创建失败就停下，否则下一步可能会覆盖别人写的 notes。
    let rc = file_create(b"notes");
    if rc != 0 {
        if rc == -abi::EEXIST {
            write_all(b"notes exists\n");
        } else {
            write_all(b"create failed\n");
        }
        return 1;
    }
    // 切片里只有正文。提示消息里的换行只送往终端。
    if file_write(b"notes", word) != 0 {
        write_all(b"write failed\n");
        return 1;
    }
    if write_all(b"saved notes\n") { 0 } else { 1 }
}

// 沿用模板的启动和退出代码。正常返回时，入口把返回值交给 exit。
oslab_app::rust_app_entry!(app_main);

#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>) -> ! {
    // 发生 panic 时直接退出，给内核一个区别于正常返回的状态码。
    unsafe { oslab_app::basic::oslab_rust_sys_exit(99) }
}
