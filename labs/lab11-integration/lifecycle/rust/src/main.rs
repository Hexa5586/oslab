#![no_std]
#![no_main]
mod result;
use result::{get, put, wait, wait_round};
fn child(argc: usize, argv: *const *const u8) -> i32 {
    let Some(text) = (unsafe { oslab_app::argv_bytes(argc, argv, 1) }) else {
        return 110;
    };
    let status = text.iter().fold(0i32, |v, b| v * 10 + i32::from(b - b'0'));
    put(0, 1);
    while get(1) != 1 {
        if get(1) == 255 {
            unsafe { oslab_app::basic::oslab_rust_sys_exit(120) }
        }
        if get(1) == 3 {
            // read前后的字段只由本U任务写。删队列失权时应EBADF；
            // owner已真正退出时则保留输入，两种情形由各自S入口分别观察。
            let mut byte = 0xa5;
            put(5, (-99i64) as u64);
            put(6, u64::from(byte));
            put(0, 7);
            let returned = unsafe { oslab_app::basic::oslab_rust_sys_read(0, &mut byte, 1) };
            put(5, returned as u64);
            put(6, u64::from(byte));
            put(0, 8);
            wait(4);
            put(1, 0);
            put(0, 1);
        }
        wait_round();
    }
    let mut value = 1u64;
    for i in 1..=23 {
        value = value * 3 + i
    }
    put(7, value);
    put(0, 2);
    wait(2);
    status
}
oslab_app::rust_app_entry!(child);
#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(124) }
}
