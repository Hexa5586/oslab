// 父任务用同一条队列接收普通消息和子任务的完成通知。
#![no_std]
#![no_main]
mod result;
use result::{get, put, wait, wait_round, Record, oslab_lifecycle_result};

fn pause(phase: u64, command: u64) {
    put(0, phase);
    wait(command);
    put(1, 0);
}
fn receive(queue: u64, index: usize) -> bool {
    let mut record = oslab_app::mq::Record {
        kind: 0xa5a5a5a5,
        payload_length: 0xa5a5a5a5,
        source_task_id: 0xa5a5a5a5a5a5a5a5,
        completion_status: 0xa5a5a5a5u32 as i32,
        completion_reason: 0xa5a5a5a5,
        reserved_zero: 0xa5a5a5a5a5a5a5a5,
        payload: [0xa5; 64],
    };
    let rc = oslab_app::mq::mq_recv(queue, &mut record);
    put(5, rc as u64);
    let value = Record {
        kind: record.kind,
        length: record.payload_length,
        source: record.source_task_id,
        status: record.completion_status,
        reason: record.completion_reason,
        reserved: record.reserved_zero,
        payload: record.payload,
    };
    unsafe {
        core::ptr::write_volatile(
            core::ptr::addr_of_mut!(oslab_lifecycle_result.records)
                .cast::<Record>()
                .add(index),
            value,
        )
    };
    rc == 0
}


// 删除后的owner先停在phase3。命令5让本任务调用read，命令6确认S端
// 已观察到返回结果，再恢复原有的DATA哨兵流程；不用内核私有输入字段。
fn pause_after_completion() {
    put(0, 3);
    while get(1) != 3 {
        if get(1) == 255 {
            unsafe { oslab_app::basic::oslab_rust_sys_exit(120) }
        }
        if get(1) == 5 {
            let mut byte = 0xa5;
            put(32, (-99i64) as u64);
            put(33, u64::from(byte));
            put(0, 7);
            let returned = unsafe { oslab_app::basic::oslab_rust_sys_read(0, &mut byte, 1) };
            put(32, returned as u64);
            put(33, u64::from(byte));
            pause(8, 6);
            put(0, 3);
        }
        wait_round();
    }
    put(1, 0);
}
// argv[1] 指定父任务执行哪一种操作，取值与 result.h 的枚举相同。
const REPEAT_CHILDREN: u8 = 0;
const LATE_READ: u8 = 1;
const NORMAL_THEN_FAULT: u8 = 2;
const DELETE_QUEUE: u8 = 3;
const EXIT_OWNER: u8 = 4;
const CHECK_OLD_QUEUE: u8 = 5;
const FAULT_THEN_NORMAL: u8 = 6;

fn owner(argc: usize, argv: *const *const u8) -> i32 {
    let Some(mode) = (unsafe { oslab_app::argv_bytes(argc, argv, 1) })
        .and_then(|x| x.first())
        .map(|x| x - b'0')
    else {
        return 90;
    };
    if mode > FAULT_THEN_NORMAL {
        return 91;
    }
    if mode == CHECK_OLD_QUEUE {
        let Some(text) = (unsafe { oslab_app::argv_bytes(argc, argv, 2) }) else {
            return 92;
        };
        let old = text.iter().fold(0u64, |v, b| v * 10 + u64::from(b - b'0'));
        receive(old, 0);
        put(3, oslab_app::mq::oslab_rust_sys_mq_create() as u64);
        pause(1, 1);
        if !receive(get(3), 1) {
            return 93;
        }
        pause(4, 4);
        return if oslab_app::mq::oslab_rust_sys_mq_destroy(get(3)) == 0 {
            0
        } else {
            94
        };
    }
    put(3, oslab_app::mq::oslab_rust_sys_mq_create() as u64);
    if get(3) as i64 <= 0 {
        return 95;
    }
    let cycles = if mode == REPEAT_CHILDREN {
        9
    } else if matches!(mode, NORMAL_THEN_FAULT | FAULT_THEN_NORMAL) {
        2
    } else {
        1
    };
    for i in 0..cycles {
        put(2, i);
        pause(1, 1);
        let status = if mode == REPEAT_CHILDREN {
            if i == 8 { 23 } else { i as u8 }
        } else if mode == LATE_READ {
            7
        } else if matches!(mode, NORMAL_THEN_FAULT | FAULT_THEN_NORMAL) {
            0
        } else {
            23
        };
        let digits = [b'0' + status / 10, b'0' + status % 10];
        let Some(arg) = oslab_app::spawn_argument(if status < 10 { &digits[1..] } else { &digits })
        else {
            return 96;
        };
        let child =
            if (mode == NORMAL_THEN_FAULT && i == 1) || (mode == FAULT_THEN_NORMAL && i == 0) {
                oslab_app::spawn(b"lifecycle-trap", &[], get(3))
            } else {
                oslab_app::spawn(b"lifecycle-rust-child", &[arg], get(3))
            };
        put(4, child as u64);
        if child <= 0 {
            return 96;
        }
        pause(2, 2);
        if mode == EXIT_OWNER {
            put(0, 3);
            return 0;
        }
        if mode == DELETE_QUEUE {
            let rc = oslab_app::mq::oslab_rust_sys_mq_destroy(get(3));
            put(5, rc as u64);
            if rc != 0 {
                return 97;
            }
            receive(get(3), 0);
            put(6, oslab_app::mq::oslab_rust_sys_mq_create() as u64);
        } else {
            put(0, 6);
            if !receive(get(3), 0) {
                return 98;
            }
        }
        pause_after_completion();
        if !receive(if mode == DELETE_QUEUE { get(6) } else { get(3) }, 1) {
            return 99;
        }
        pause(4, 4);
    }
    let rc = oslab_app::mq::oslab_rust_sys_mq_destroy(if mode == DELETE_QUEUE {
        get(6)
    } else {
        get(3)
    });
    put(5, rc as u64);
    put(0, 5);
    if rc == 0 { 0 } else { 100 }
}
oslab_app::rust_app_entry!(owner);
#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(124) }
}
