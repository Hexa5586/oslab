// SPDX-License-Identifier: MIT
#![no_std]
#![no_main]

mod manifest {
    include!(concat!(env!("OUT_DIR"), "/manifest_values.rs"));
}

// 普通U程序自己的结果；课程经正常copy_in读取，不要求内核维护评分结构。
#[used]
#[unsafe(no_mangle)]
static mut oslab_soak_result: [u64; 8 + manifest::SOAK_CYCLES] = {
    let mut words = [0; 8 + manifest::SOAK_CYCLES];
    words[0] = 0x4f534c534f414b31;
    words[1] = 1;
    words[2] = 1;
    words[7] = (-99i64) as u64;
    words
};
fn result(index: usize, value: u64) {
    unsafe {
        (&raw mut oslab_soak_result)
            .cast::<u64>()
            .add(index)
            .write_volatile(value);
    }
}
fn write(bytes: &[u8]) -> bool {
    unsafe {
        oslab_app::basic::oslab_rust_sys_write(1, bytes.as_ptr(), bytes.len() as u64)
            == bytes.len() as i64
    }
}

fn write_uint(mut value: u64) -> bool {
    let mut digits = [0u8; 20];
    let mut count = 0;
    loop {
        digits[count] = b'0' + (value % 10) as u8;
        count += 1;
        value /= 10;
        if value == 0 {
            break;
        }
    }
    while count > 0 {
        count -= 1;
        if !write(&digits[count..count + 1]) {
            return false;
        }
    }
    true
}

#[path = "../../../../support/kernel-test/guest-case.rs"]
mod guest_case;

fn run_owner(argc: usize, argv: *const *const u8) -> i32 {
    if argc != 2 || argv.is_null() {
        return 90;
    }
    let Some(run_argument) = (unsafe { oslab_app::argv_bytes(argc, argv, 1) }) else {
        return 90;
    };
    if run_argument.len() != 1 || !(b'0'..=b'3').contains(&run_argument[0]) {
        return 90;
    }
    let run_id = (run_argument[0] - b'0') as u64;
    result(3, run_id);
    result(4, 1);
    let queue = oslab_app::mq::oslab_rust_sys_mq_create();
    if queue <= 0 {
        return 91;
    }
    let mut ids = [0u64; manifest::SOAK_CYCLES];
    let mut record = oslab_app::mq::Record {
        kind: 0,
        payload_length: 0,
        source_task_id: 0,
        completion_status: 0,
        completion_reason: 0,
        reserved_zero: 0,
        payload: [0; oslab_app::abi::MQ_PAYLOAD_BYTES as usize],
    };
    let _ = write("[Rust] 启动一个子任务，核对它的退出通知，再启动下一个。\n".as_bytes());
    for index in 0..manifest::SOAK_CYCLES {
        let status = (index % 8) as i32;
        let digit = [b'0' + status as u8];
        let Some(argument) = oslab_app::spawn_argument(&digit) else {
            return 92;
        };
        let child = oslab_app::spawn(b"soak-r-child", &[argument], queue as u64);
        if child <= 0 {
            return 93;
        }
        if ids[..index].contains(&(child as u64)) {
            return 94;
        }
        ids[index] = child as u64;
        if oslab_app::mq::mq_recv(queue as u64, &mut record) != 0 {
            return 95;
        }
        let Some(event) = oslab_app::mq::completion_event(&record) else {
            return 96;
        };
        if event.task_id != child as u64
            || event.status != status
            || event.reason != oslab_app::abi::MQ_COMPLETION_REASON_NORMAL_EXIT
            || record.payload_length != 0
            || record.reserved_zero != 0
            || record.payload.iter().any(|byte| *byte != 0)
        {
            return 97;
        }
        result(8 + index, child as u64);
        result(5, index as u64 + 1);
        if !write(b"SOAK_ID R run=")
            || !write_uint(run_id)
            || !write(b" cycle=")
            || !write_uint(index as u64)
            || !write(b" task_id=")
            || !write_uint(child as u64)
            || !write(b"\n")
        {
            return 98;
        }
    }
    // 最后一个child完成后，再以普通FIFO哨兵拒绝额外完成记录。
    let marker = oslab_app::mq::ordinary_message(&[0x5a]).unwrap();
    if oslab_app::mq::mq_send(queue as u64, &marker) != 0
        || oslab_app::mq::mq_recv(queue as u64, &mut record) != 0
        || record.kind != 1
        || record.payload_length != 1
        || record.payload[0] != 0x5a
        || record.completion_status != 0
        || record.completion_reason != 0
        || record.reserved_zero != 0
        || record.payload[1..].iter().any(|b| *b != 0)
    {
        return 102;
    }
    let destroyed = oslab_app::mq::oslab_rust_sys_mq_destroy(queue as u64);
    result(7, destroyed as u64);
    if destroyed != 0 {
        return 99;
    }
    if !write(b"SOAK_R_RUN_OK run=")
        || !write_uint(run_id)
        || !write(b" cycles=")
        || !write_uint(manifest::SOAK_CYCLES as u64)
        || !write(b" unique_ids=")
        || !write_uint(manifest::SOAK_CYCLES as u64)
        || !write(b" completions=")
        || !write_uint(manifest::SOAK_CYCLES as u64)
        || !write(b" queue_destroyed=1\n")
    {
        return 100;
    }
    0
}

fn owner(argc: usize, argv: *const *const u8) -> i32 {
    guest_case::start("soak.repeated-rust", "rust");
    let status = run_owner(argc, argv);
    guest_case::end("soak.repeated-rust", "rust", status);
    // 成功或真实失败都在普通退出前yield，不在reap后读已失效的借用空间。
    result(6, 1);
    unsafe {
        oslab_app::basic::oslab_rust_sys_yield();
    }
    status
}

oslab_app::rust_app_entry!(owner);

#[panic_handler]
fn panic(_information: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(101) }
}
