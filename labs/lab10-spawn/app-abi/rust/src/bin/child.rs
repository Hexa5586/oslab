#![no_std]
#![no_main]

use oslab_app::argv_bytes;

#[panic_handler]
fn panic(_info: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(99) }
}

fn app_main(argc: usize, argv: *const *const u8) -> i32 {
    if argc != 3 {
        return 1;
    }
    if !unsafe { *argv.add(argc) }.is_null() {
        return 5;
    }
    let (Some(name), Some(first), Some(second)) = (unsafe {
        (
            argv_bytes(argc, argv, 0),
            argv_bytes(argc, argv, 1),
            argv_bytes(argc, argv, 2),
        )
    }) else {
        return 2;
    };
    if name != b"app-abi-rust-child" || first != b"alpha" || second != b"two words" {
        return 3;
    }
    let marker = "[实验十/Rust子任务] 收到程序名、alpha 和 two words，返回 41。\n".as_bytes();
    if unsafe { oslab_app::basic::oslab_rust_sys_write(1, marker.as_ptr(), marker.len() as u64) }
        != marker.len() as i64
    {
        return 4;
    }
    41
}

oslab_app::rust_app_entry!(app_main);
