#![no_std]
#![no_main]

use oslab_app::argv_bytes;

#[used]
static mut DATA_ANCHOR: u64 = 1;

#[panic_handler]
fn panic(_info: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(99) }
}

fn check_limits(argc: usize, argv: *const *const u8) -> i32 {
    if argv.is_null() || !unsafe { *argv.add(argc) }.is_null() {
        return 1;
    }
    let mut total = 0;
    for i in 0..argc {
        let Some(arg) = (unsafe { argv_bytes(argc, argv, i) }) else {
            return 2;
        };
        if i == 0 {
            if arg != b"spawn-rust-child" {
                return 1;
            }
        } else {
            if (i <= 15 && arg.len() != 255) || (i > 16 && !arg.is_empty()) {
                return 3;
            }
            if i <= 16 {
                let Some(tail) = arg.strip_prefix("中".as_bytes()) else {
                    return 4;
                };
                if tail.iter().any(|&b| b != b'x') {
                    return 4;
                }
            }
        }
        total += arg.len() + 1;
    }
    if total == 4096 { 32 } else { 5 }
}

fn app_main(argc: usize, argv: *const *const u8) -> i32 {
    if unsafe { core::ptr::addr_of!(DATA_ANCHOR).read_volatile() } != 1 {
        return 4;
    }
    if argc == 32 {
        return check_limits(argc, argv);
    }
    if argc != 4 || argv.is_null() || !unsafe { *argv.add(argc) }.is_null() {
        return 1;
    }
    let (Some(name), Some(first), Some(second), Some(third)) = (unsafe {
        (
            argv_bytes(argc, argv, 0),
            argv_bytes(argc, argv, 1),
            argv_bytes(argc, argv, 2),
            argv_bytes(argc, argv, 3),
        )
    }) else {
        return 2;
    };
    if name != b"spawn-rust-child"
        || first != b"alpha"
        || second != b"two words"
        || !third.is_empty()
    {
        return 3;
    }
    let log = "[实验十/Rust 子任务] 收到 alpha、two words 和空串，返回 23\n";
    unsafe {
        let _ = oslab_app::basic::oslab_rust_sys_write(1, log.as_ptr(), log.len() as u64);
    }
    23
}

oslab_app::rust_app_entry!(app_main);
