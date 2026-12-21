#![no_std]
// 与 C 程序共享结果页布局。command 由内核调用者在两次调度之间改写。
use core::ptr::{read_volatile, write_volatile};
#[cfg(scheduler_kind = "sleep")]
use oslab_abi::oslab_timespec as Timespec;
unsafe extern "C" {
    fn oslab_workload_anchor();
    #[cfg(scheduler_kind = "sleep")]
    fn oslab_rust_sys_sleep(request: *const Timespec, remainder: *mut Timespec) -> i64;
    #[cfg(scheduler_kind = "input")]
    fn oslab_rust_sys_read(fd: i32, buffer: *mut u8, bytes: u64) -> i64;
    #[cfg(any(scheduler_kind = "sleep-peer", scheduler_kind = "input-peer"))]
    fn oslab_rust_sys_yield() -> i64;
    fn oslab_rust_sys_exit(status: i32) -> !;
}
#[cfg(scheduler_cookie = "39")]
const COOKIE: u64 = 39;
#[cfg(not(scheduler_cookie = "39"))]
const COOKIE: u64 = 17;

#[repr(C)]
struct Result {
    entered: u64,
    progress: u64,
    phase: u64,
    done: u64,
    cookie: u64,
    before_ticks: u64,
    after_ticks: u64,
    read_return: u64,
    byte: u64,
    command: u64,
    tail_error: u64,
}
#[unsafe(no_mangle)]
#[unsafe(link_section = ".data.course_result")]
static mut oslab_scheduler_course_result: Result = Result {
    entered: 0,
    progress: 0,
    phase: 0,
    done: 0,
    cookie: COOKIE,
    before_ticks: 0,
    after_ticks: 0,
    read_return: 0,
    byte: 0,
    command: 0,
    tail_error: 0,
};
macro_rules! get {
    ($field:ident) => {
        unsafe { read_volatile(&raw const oslab_scheduler_course_result.$field) }
    };
}
macro_rules! put {
    ($field:ident, $value:expr) => {{
        let value = $value;
        unsafe { write_volatile(&raw mut oslab_scheduler_course_result.$field, value) }
    }};
}

#[cfg(any(scheduler_kind = "sleep", scheduler_kind = "sleep-peer"))]
fn ticks() -> u64 {
    let value;
    unsafe { core::arch::asm!("rdtime {}", out(reg) value, options(nostack)) };
    value
}

#[cfg(any(scheduler_kind = "sleep-peer", scheduler_kind = "input-peer"))]
fn wait_for(command: u64) -> bool {
    while get!(command) < command {
        if unsafe { oslab_rust_sys_yield() } != 0 {
            return false;
        }
    }
    true
}

#[cfg(scheduler_kind = "exit")]
fn check_args(argc: u64, argv: usize, sp: usize) -> u64 {
    if sp & 15 != 0 || argc != 4 || unsafe { (sp as *const u64).read() } != argc || argv != sp + 8 {
        return 1;
    }
    let arg = |i: usize| unsafe { (argv as *const *const u8).add(i).read() };
    if !arg(4).is_null() || !arg(5).is_null() {
        return 2;
    }
    let same = |i, bytes: &[u8]| {
        let p = arg(i);
        !p.is_null()
            && bytes
                .iter()
                .enumerate()
                .all(|(j, b)| unsafe { p.add(j).read_volatile() == *b })
    };
    if !same(0, b"exit\0") || !same(1, "中\0".as_bytes()) {
        return 3;
    }
    if !same(2, if COOKIE == 17 { b"A\0" } else { b"B\0" }) || !same(3, b"\0") {
        return 4;
    }
    0
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_user_main(_argc: u64, _argv: usize, _sp: usize) -> ! {
    unsafe { oslab_workload_anchor() };
    put!(entered, 1);
    #[cfg(scheduler_kind = "counter")]
    let good = {
        while get!(command) == 0 {
            put!(progress, get!(progress) + 1);
        }
        get!(progress) > 0
    };
    #[cfg(scheduler_kind = "sleep")]
    let good = {
        let delay = Timespec {
            seconds: 0,
            nanoseconds: 200_000_000,
        };
        put!(before_ticks, ticks());
        put!(phase, 1);
        let returned = unsafe { oslab_rust_sys_sleep(&delay, core::ptr::null_mut()) };
        put!(after_ticks, ticks());
        put!(read_return, returned as u64);
        put!(phase, 2);
        returned == 0
    };
    #[cfg(scheduler_kind = "input")]
    let good = {
        let mut data = [0, 0xa5, 0xa5, 0xa5];
        put!(phase, 1);
        let returned = unsafe { oslab_rust_sys_read(0, data.as_mut_ptr(), 4) };
        put!(read_return, returned as u64);
        put!(byte, data[0] as u64);
        let changed = (1..4).find(|&i| data[i] != 0xa5).unwrap_or(0);
        put!(tail_error, changed as u64);
        put!(phase, 2);
        returned == 1 && data == [b'q', 0xa5, 0xa5, 0xa5]
    };
    #[cfg(any(scheduler_kind = "sleep-peer", scheduler_kind = "input-peer"))]
    let good = {
        #[cfg(scheduler_kind = "sleep-peer")]
        let total = 300_000;
        #[cfg(scheduler_kind = "input-peer")]
        let total = 3_000_000;
        let started = wait_for(1);
        put!(progress, get!(progress) + 1);
        // 记录 B 第一次加一的时刻。以后内核可以随时读这份记录。
        #[cfg(scheduler_kind = "sleep-peer")]
        put!(after_ticks, ticks());
        for _ in 1..total {
            put!(progress, get!(progress) + 1);
        }
        started && get!(progress) == total
    };
    #[cfg(scheduler_kind = "exit")]
    let good = {
        let error = check_args(_argc, _argv, _sp);
        put!(phase, error);
        error == 0
    };
    put!(done, 1);
    #[cfg(scheduler_kind = "input-peer")]
    let good = wait_for(2) && good;
    #[cfg(scheduler_kind = "exit")]
    let normal = if COOKIE == 17 { -233 } else { 0x117 };
    #[cfg(not(scheduler_kind = "exit"))]
    let normal = 0;
    let status = if good && get!(cookie) == COOKIE {
        normal
    } else {
        7
    };
    unsafe { oslab_rust_sys_exit(status) }
}
