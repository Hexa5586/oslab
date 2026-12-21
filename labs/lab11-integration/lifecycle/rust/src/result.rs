//! 课程U自己的普通数据，与学生内核内部结构无关。
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Record {
    pub kind: u32,
    pub length: u32,
    pub source: u64,
    pub status: i32,
    pub reason: u32,
    pub reserved: u64,
    pub payload: [u8; 64],
}
#[repr(C)]
pub struct Result {
    pub phase: u64,
    pub command: u64,
    pub cycle: u64,
    pub queue: i64,
    pub child: i64,
    pub operation: i64,
    pub replacement: u64,
    pub continued: u64,
    pub records: [Record; 2],
    // read结果独立保存，旧队列错误和替代队列ID仍供原场景核对。
    pub input_return: i64,
    pub input_byte: u64,
}
const EMPTY: Record = Record {
    kind: 0,
    length: 0,
    source: 0,
    status: 0,
    reason: 0,
    reserved: 0,
    payload: [0; 64],
};
#[unsafe(no_mangle)]
pub static mut oslab_lifecycle_result: Result = Result {
    phase: 0,
    command: 0,
    cycle: 0,
    queue: 0,
    child: 0,
    operation: 0,
    replacement: 0,
    continued: 0,
    records: [EMPTY; 2],
    input_return: 0,
    input_byte: 0,
};
pub fn get(index: usize) -> u64 {
    unsafe {
        core::ptr::read_volatile(
            core::ptr::addr_of!(oslab_lifecycle_result)
                .cast::<u64>()
                .add(index),
        )
    }
}
pub fn put(index: usize, value: u64) {
    unsafe {
        core::ptr::write_volatile(
            core::ptr::addr_of_mut!(oslab_lifecycle_result)
                .cast::<u64>()
                .add(index),
            value,
        )
    }
}
// 另一任务等待宿主UART时，定时睡眠让调度器也能进入空闲轮询。
pub fn wait_round() {
    if get(1) == 7 {
        let delay = oslab_app::basic::SysTimespec {
            tv_sec: 0,
            tv_nsec: 1_000_000,
        };
        unsafe {
            oslab_app::basic::oslab_rust_sys_sleep(&delay, core::ptr::null_mut());
        }
    } else {
        unsafe {
            oslab_app::basic::oslab_rust_sys_yield();
        }
    }
}

pub fn wait(command: u64) {
    while get(1) != command {
        if get(1) == 255 {
            unsafe { oslab_app::basic::oslab_rust_sys_exit(120) }
        }
        wait_round();
    }
}
