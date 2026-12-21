#![no_std]
// 每个任务都有一份 Work，布局和 work.h 相同。用户只调用课程的 Rust 系统调用库。
use core::ptr::{null, null_mut, read_volatile, write_volatile};
use oslab_abi::{oslab_mq_message as Message, oslab_mq_record as Record};

#[repr(C)]
struct Results {
    rc: [i64; 64],
    received: [Record; 21],
}

#[repr(C)]
struct Work {
    role: u64,
    queue: u64,
    arg: u64,
    release: u64,
    phase: u64,
    result: Results,
}

const _: [(); 2568] = [(); core::mem::size_of::<Work>()];
// 所有字段都是定宽整数或整数数组。
#[unsafe(no_mangle)]
static mut oslab_mq_work: Work = unsafe { core::mem::zeroed() };

unsafe extern "C" {
    fn oslab_rust_sys_mq_create() -> i64;
    fn oslab_rust_sys_mq_send(queue: u64, message: *const Message) -> i64;
    fn oslab_rust_sys_mq_recv(queue: u64, record: *mut Record) -> i64;
    fn oslab_rust_sys_mq_destroy(queue: u64) -> i64;
    fn oslab_rust_sys_yield() -> i64;
    fn oslab_rust_sys_exit(status: i32) -> !;
}

const SEND_ONE: u64 = 1;
const READ_FOUR: u64 = 2;
const WRAP: u64 = 3;
const WAIT: u64 = 4;
const SEND_TWO: u64 = 5;
const POINTERS: u64 = 6;
const OWNER: u64 = 7;
const RESERVATION: u64 = 8;
const CANCEL: u64 = 9;
const CHILD: u64 = 10;

fn message(tag: u8) -> Message {
    let mut m = Message {
        requested_kind: 0,
        payload_length: 1,
        payload: [0; 64],
    };
    m.payload[0] = tag;
    m
}

fn send(q: u64, tag: u8) -> i64 {
    unsafe { oslab_rust_sys_mq_send(q, &message(tag)) }
}

fn receive(q: u64, record: &mut Record) -> i64 {
    unsafe { oslab_rust_sys_mq_recv(q, record) }
}

fn mark(phase: u64) {
    unsafe { write_volatile(&raw mut oslab_mq_work.phase, phase) }
}

fn pause() {
    mark(1);
    unsafe {
        while read_volatile(&raw const oslab_mq_work.release) == 0 {
            if oslab_rust_sys_yield() != 0 {
                oslab_rust_sys_exit(1);
            }
        }
    }
}

fn wrap(out: &mut Results) {
    let rc = &mut out.rc;
    rc[0] = unsafe { oslab_rust_sys_mq_create() };
    if rc[0] <= 0 {
        return;
    }
    let q = rc[0] as u64;
    rc[1] = unsafe { oslab_rust_sys_mq_create() };
    if rc[1] > 0 {
        unsafe { oslab_rust_sys_mq_destroy(rc[1] as u64) };
    }
    for i in 0..16 {
        rc[10 + i] = send(q, i as u8);
        if rc[10 + i] != 0 {
            return;
        }
    }
    rc[2] = send(q, 16);
    rc[3] = unsafe { oslab_rust_sys_mq_send(q, null()) };
    let mut m = message(0);
    m.requested_kind = 2;
    m.payload_length = 0;
    rc[4] = unsafe { oslab_rust_sys_mq_send(q, &m) };
    m.requested_kind = 0;
    m.payload_length = 65;
    rc[5] = unsafe { oslab_rust_sys_mq_send(q, &m) };
    m.payload_length = 1;
    m.payload[63] = 1;
    rc[6] = unsafe { oslab_rust_sys_mq_send(q, &m) };
    for i in 0..5 {
        rc[32 + i] = receive(q, &mut out.received[i]);
        if rc[32 + i] != 0 {
            return;
        }
    }
    for i in 16..21 {
        rc[10 + i] = send(q, i as u8);
        if rc[10 + i] != 0 {
            return;
        }
    }
    rc[7] = send(q, 21);
    for i in 5..21 {
        rc[32 + i] = receive(q, &mut out.received[i]);
        if rc[32 + i] != 0 {
            return;
        }
    }
    rc[8] = unsafe { oslab_rust_sys_mq_destroy(q) };
    rc[9] = unsafe { oslab_rust_sys_mq_create() };
    if rc[9] > 0 {
        rc[53] = unsafe { oslab_rust_sys_mq_destroy(rc[9] as u64) };
    }
}

fn pointers(out: &mut Results, q: u64) {
    let rc = &mut out.rc;
    // 本任务栈的最后八字节。只把越界区间作为原始指针交给系统调用。
    let prefix = 0x3fff_feff_f8usize as *mut u64;
    unsafe {
        write_volatile(prefix, 1 << 32);
        rc[0] = oslab_rust_sys_mq_send(q, null());
        rc[1] = oslab_rust_sys_mq_send(q, usize::MAX as *const Message);
        rc[2] = oslab_rust_sys_mq_send(q, prefix.cast());
    }
    rc[3] = send(q, b'A');
    rc[4] = send(q, b'B');
    if rc[3] != 0 || rc[4] != 0 {
        return;
    }
    for i in 0..3 {
        rc[10 + i] = send(q, b'C' + i as u8);
        if rc[10 + i] != 0 {
            return;
        }
    }
    unsafe {
        write_volatile(prefix, 0x5555_5555_5555_5555);
        rc[5] = oslab_rust_sys_mq_recv(q, usize::MAX as *mut Record);
        rc[6] = oslab_rust_sys_mq_recv(q, null_mut());
        rc[7] = oslab_rust_sys_mq_recv(q, prefix.cast());
        rc[8] = (read_volatile(prefix) == 0x5555_5555_5555_5555) as i64;
    }
    rc[13] = receive(q, &mut out.received[0]);
    rc[14] = receive(q, &mut out.received[1]);
}

fn completion(out: &mut Results, q: u64, cancel: bool) {
    let rc = &mut out.rc;
    if cancel {
        rc[0] = unsafe { oslab_rust_sys_mq_destroy(q) };
        rc[1] = unsafe { oslab_rust_sys_mq_create() };
        pause();
        rc[2] = receive(q, &mut out.received[0]);
        if rc[1] <= 0 {
            return;
        }
        let newer = rc[1] as u64;
        for i in 0..16 {
            rc[10 + i] = send(newer, i as u8);
            if rc[10 + i] != 0 {
                return;
            }
        }
        rc[3] = send(newer, 16);
        for i in 0..16 {
            rc[32 + i] = receive(newer, &mut out.received[i + 1]);
            if rc[32 + i] != 0 {
                return;
            }
        }
        rc[4] = unsafe { oslab_rust_sys_mq_destroy(newer) };
    } else {
        rc[0] = unsafe { oslab_rust_sys_mq_create() };
        let forged = Message {
            requested_kind: 2,
            payload_length: 0,
            payload: [0; 64],
        };
        rc[1] = unsafe { oslab_rust_sys_mq_send(rc[0] as u64, &forged) };
        rc[2] = unsafe { oslab_rust_sys_mq_destroy(rc[0] as u64) };
        rc[3] = send(q, b'A');
        rc[4] = unsafe { oslab_rust_sys_mq_send(q, null()) };
        rc[5] = unsafe { oslab_rust_sys_mq_recv(q, null_mut()) };
        rc[6] = send(q, b'A');
        pause();
        rc[7] = unsafe { oslab_rust_sys_mq_recv(q, null_mut()) };
        rc[8] = send(q, b'A');
        if rc[8] != -16 {
            return;
        }
        rc[9] = receive(q, &mut out.received[0]);
        rc[10] = send(q, b'A');
        if rc[10] == 0 {
            rc[11] = receive(q, &mut out.received[1]);
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_user_main() -> ! {
    // 调度开始前内核已经填好前三项，之后只有本任务修改结果区。
    let (role, q, arg, out) = unsafe {
        (
            read_volatile(&raw const oslab_mq_work.role),
            read_volatile(&raw const oslab_mq_work.queue),
            read_volatile(&raw const oslab_mq_work.arg),
            &mut *(&raw mut oslab_mq_work.result),
        )
    };
    match role {
        SEND_ONE => {
            out.rc[0] = unsafe { oslab_rust_sys_mq_destroy(q) };
            out.rc[1] = send(q, arg as u8);
        }
        READ_FOUR => {
            for i in 0..4 {
                out.rc[i] = receive(q, &mut out.received[i]);
                if out.rc[i] != 0 {
                    break;
                }
            }
        }
        WRAP => wrap(out),
        WAIT => {
            mark(1);
            out.rc[0] = receive(q, &mut out.received[0]);
            if arg != 0 {
                out.rc[1] = send(q, b'A');
                out.rc[2] = unsafe { oslab_rust_sys_mq_recv(q, null_mut()) };
            }
        }
        SEND_TWO => {
            out.rc[0] = send(q, b'A');
            out.rc[1] = send(q, b'B');
        }
        POINTERS => pointers(out, q),
        OWNER => pause(),
        RESERVATION | CANCEL => completion(out, q, role == CANCEL),
        CHILD => {
            pause();
            unsafe { oslab_rust_sys_exit(23) }
        }
        _ => unsafe { oslab_rust_sys_exit(2) },
    }
    mark(2);
    unsafe { oslab_rust_sys_exit(0) }
}
