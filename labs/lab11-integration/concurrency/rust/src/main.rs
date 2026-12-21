// SPDX-License-Identifier: MIT
#![no_std]
#![no_main]

use core::ptr::{null_mut, read_volatile, write_volatile};
use oslab_app::basic::{
    SysTimespec, oslab_rust_sys_sleep, oslab_rust_sys_write, oslab_rust_sys_yield,
};

const INITIAL: u64 = 0x504152454e545f31;
const ACTOR_VALUE: u64 = 0x4143544f525f3031;
const START_ACTOR: u64 = 1;
const SLEEP_NS: i64 = 50_000_000;

// 布局见 probe.h。链接脚本把两个用户程序各自的 Probe 放到 0x40000。
#[repr(C)]
pub struct Probe {
    tag: u64,
    child: u64,
    counter: u64,
    stage: u64,
    command: u64,
}

#[unsafe(no_mangle)]
#[unsafe(link_section = ".concurrent_probe")]
pub static mut CONCURRENT_ISOLATION_PROBE: Probe = Probe {
    tag: INITIAL,
    child: 0,
    counter: 0,
    stage: 0,
    command: 0,
};

fn fail(message: &str, code: i32) -> i32 {
    unsafe { oslab_rust_sys_write(1, message.as_ptr(), message.len() as u64) };
    code
}

fn report(line: &[u8], stage: u64) -> bool {
    unsafe {
        if oslab_rust_sys_write(1, line.as_ptr(), line.len() as u64) != line.len() as i64 {
            return false;
        }
        // 打印成功后才能推进阶段。否则输出前恰好到点，S 就会过早通知 C 停下。
        write_volatile(&raw mut CONCURRENT_ISOLATION_PROBE.stage, stage);
    }
    true
}

fn ticks() -> u64 {
    let value;
    unsafe { core::arch::asm!("rdtime {}", out(reg) value, options(nostack)) };
    value
}

fn pause() -> bool {
    let delay = SysTimespec {
        tv_sec: 0,
        tv_nsec: SLEEP_NS,
    };
    let before = ticks();
    let rc = unsafe { oslab_rust_sys_sleep(&delay, null_mut()) };
    rc == 0 && ticks().wrapping_sub(before) >= SLEEP_NS as u64 / 100
}

fn ready() -> bool {
    // spawn 返回前后都有可能抢占父任务。等 S 读到第一个非零计数再开始。
    for _ in 0..20_000 {
        unsafe {
            let command = read_volatile(&raw const CONCURRENT_ISOLATION_PROBE.command);
            if command != 0 {
                return command == START_ACTOR
                    && read_volatile(&raw const CONCURRENT_ISOLATION_PROBE.tag) == INITIAL;
            }
            if oslab_rust_sys_yield() != 0 {
                break;
            }
        }
    }
    false
}

fn actor(_argc: usize, _argv: *const *const u8) -> i32 {
    if !ready() {
        return fail(
            "CONCURRENT ERROR Rust 没有等到开始标志，请查父任务的计数及两程序的私有页\n",
            70,
        );
    }
    if !report(b"CONCURRENT ACTOR_0\n", 1) {
        return 71;
    }
    if !pause() {
        return fail(
            "CONCURRENT ERROR Rust 第一次 sleep 调用失败或未满 50 毫秒就返回了\n",
            72,
        );
    }
    unsafe { write_volatile(&raw mut CONCURRENT_ISOLATION_PROBE.tag, ACTOR_VALUE) };
    if !report(b"CONCURRENT ACTOR_1\n", 2) {
        return 74;
    }
    if !pause() {
        return fail(
            "CONCURRENT ERROR Rust 第二次 sleep 调用失败或未满 50 毫秒就返回了\n",
            75,
        );
    }
    if unsafe { read_volatile(&raw const CONCURRENT_ISOLATION_PROBE.tag) } != ACTOR_VALUE {
        return fail(
            "CONCURRENT ERROR Rust 睡醒后，自己写到 0x40000 的值变了\n",
            73,
        );
    }
    if !report(b"CONCURRENT ACTOR_2\n", 3) {
        return 76;
    }
    0
}

oslab_app::rust_app_entry!(actor);

#[panic_handler]
fn panic(_information: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(79) }
}
