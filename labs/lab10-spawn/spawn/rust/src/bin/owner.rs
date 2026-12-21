#![no_std]
#![no_main]

use oslab_app::{argv_bytes, spawn};

// Spawned on the cycle's main queue with the spare queue ID in argv[1]. This
// probes that a child cannot use a queue it does not own for spawn.
#[used]
static mut DATA_ANCHOR: u64 = 1;

fn app_main(argc: usize, argv: *const *const u8) -> i32 {
    // Returns 1-5 distinguish bad launch shape, missing/empty argv, and an
    // invalid or overflowing decimal queue ID; 6 means EPERM was not returned.
    if unsafe { core::ptr::addr_of!(DATA_ANCHOR).read_volatile() } != 1
        || argc != 2
        || argv.is_null()
    {
        return 1;
    }
    // The queue ID crosses the spawn boundary as one copied decimal argv string.
    let Some(text) = (unsafe { argv_bytes(argc, argv, 1) }) else {
        return 2;
    };
    let mut queue = 0u64;
    if text.is_empty() {
        return 3;
    }
    for byte in text {
        if !byte.is_ascii_digit() {
            return 4;
        }
        let Some(next) = queue
            .checked_mul(10)
            .and_then(|n| n.checked_add((byte - b'0') as u64))
        else {
            return 5;
        };
        queue = next;
    }
    // 主队列和备用队列都属于父任务。子任务能读到队列号，却不能拿它启动程序。
    if queue == 0 || spawn(b"spawn-rust-child", &[], queue) != -oslab_app::abi::EPERM {
        return 6;
    }
    unsafe {
        let _ = oslab_app::basic::oslab_rust_sys_write(
            1,
            "[实验十/Rust子任务] 用父任务的队列启动，返回 -1\n"
                .as_bytes()
                .as_ptr(),
            "[实验十/Rust子任务] 用父任务的队列启动，返回 -1\n"
                .as_bytes()
                .len() as u64,
        );
    }
    0
}

oslab_app::rust_app_entry!(app_main);

#[panic_handler]
fn panic(_information: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(99) }
}
