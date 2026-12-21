#![no_std]
#![no_main]
use oslab_app::{abi, argv_bytes, mq, spawn, spawn_argument};
#[path = "../../../../common/result.rs"]
mod result;
use result::fact;
#[used]
static mut DATA_ANCHOR: u64 = 1;
fn log_step(s: &str) {
    unsafe {
        let _ = oslab_app::basic::oslab_rust_sys_write(1, s.as_ptr(), s.len() as u64);
    }
}
fn launch(q: u64) -> i64 {
    spawn(
        b"spawn-rust-child",
        &[
            spawn_argument(b"alpha").unwrap(),
            spawn_argument(b"two words").unwrap(),
            spawn_argument(b"").unwrap(),
        ],
        q,
    )
}
fn record() -> abi::oslab_mq_record {
    abi::oslab_mq_record {
        kind: 0,
        payload_length: 0,
        source_task_id: 0,
        completion_status: 0,
        completion_reason: 0,
        reserved_zero: 0,
        payload: [0; 64],
    }
}
fn ordinary(q: u64, msg: &abi::oslab_mq_message) -> bool {
    let mut rec = record();
    let sent = mq::mq_send(q, msg);
    fact(sent);
    // 发送失败时别再接收，否则可能睡在空队列上。
    if sent != 0 {
        log_step("[实验十/Rust] 没发出 n，停止接收\n");
        return false;
    }
    fact(mq::mq_recv(q, &mut rec));
    fact((rec.kind == 1 && rec.payload_length == 1 && rec.payload[0] == b'n') as i64);
    true
}
fn completion(q: u64, child: u64) {
    let mut rec = record();
    fact(mq::mq_recv(q, &mut rec));
    fact(rec.kind as i64);
    fact((rec.source_task_id == child) as i64);
    fact(rec.completion_status as i64);
    fact(rec.completion_reason as i64);
    fact(rec.payload_length as i64);
    fact(rec.reserved_zero as i64);
    fact(rec.payload.iter().all(|v| *v == 0) as i64);
}
fn limits(q: u64) -> bool {
    let name = b"spawn-rust-child";
    let mut bytes = [b'x'; 255];
    bytes[..3].copy_from_slice("中".as_bytes());
    let mut args = [oslab_app::SpawnArg::default(); 32];
    args[..16].fill(spawn_argument(&bytes).unwrap());
    // 保留 15 个空串的 NUL。最后一个非空参数需要单独计入其结尾的 NUL。
    let last = (4096 - (name.len() + 1) - 15 * 256 - 15 - 1) as u32;
    args[15].length = last - 1;
    fact(spawn(name, &args, q)); // 33 项，4096 字节
    args[15].length = last + 1;
    fact(spawn(name, &args[..31], q)); // 32 项，4097 字节
    args[15].length = last;
    let child = spawn(name, &args[..31], q);
    fact(child);
    if child <= 0 {
        return false;
    }
    // 返回后立刻复用父任务原来的描述符和字符串。
    bytes.fill(b'y');
    args.fill(oslab_app::SpawnArg::default());
    core::hint::black_box((&bytes, &args));
    completion(q, child as u64);
    true
}
fn app_main(argc: usize, argv: *const *const u8) -> i32 {
    result::begin();
    fact(argc as i64);
    fact(
        (argc == 2
            && !argv.is_null()
            && unsafe {
                core::ptr::addr_of!(DATA_ANCHOR).read_volatile() == 1
                    && !(*argv).is_null()
                    && !(*argv.add(1)).is_null()
                    && (*argv.add(2)).is_null()
            }) as i64,
    );
    let Some(text) = (unsafe { argv_bytes(argc, argv, 1) }) else {
        return 1;
    };
    if text.len() != 1 || !(b'0'..=b'5').contains(&text[0]) {
        return 2;
    }
    let which = text[0] - b'0';
    log_step("[实验十/Rust] 建主队列和备用队列\n");
    let q = mq::oslab_rust_sys_mq_create();
    let spare = mq::oslab_rust_sys_mq_create();
    fact(q);
    fact(spare);
    fact((q != spare) as i64);
    if q <= 0 || spare <= 0 {
        return 3;
    }
    let q = q as u64;
    let spare = spare as u64;
    let mut msg = abi::oslab_mq_message {
        requested_kind: 0,
        payload_length: 1,
        payload: [0; 64],
    };
    msg.payload[0] = b'n';
    if which == 2 {
        log_step("[实验十/Rust] 先在主队列里放一个 n，再试着启动\n");
        fact(mq::mq_send(q, &msg));
        fact(launch(q));
        let mut rec = record();
        fact(mq::mq_recv(q, &mut rec));
        fact((rec.kind == 1 && rec.payload_length == 1 && rec.payload[0] == b'n') as i64);
    }
    let child = if which == 1 {
        log_step("[实验十/Rust] 把备用队列号传给子任务\n");
        let mut text = [0u8; 20];
        let mut n = spare;
        let mut start = 20;
        loop {
            start -= 1;
            text[start] = b'0' + (n % 10) as u8;
            n /= 10;
            if n == 0 {
                break;
            }
        }
        spawn(
            b"spawn-rust-owner",
            &[spawn_argument(&text[start..]).unwrap()],
            q,
        )
    } else {
        launch(q)
    };
    fact(child);
    if child <= 0 {
        return 4;
    }
    if which == 3 || which == 5 {
        log_step("[实验十/Rust] 再试主队列和备用队列\n");
        fact(launch(q));
        fact(launch(spare));
    }
    if which == 4 || which == 5 {
        log_step("[实验十/Rust] 通知还没取走，试发一条普通消息\n");
        fact(mq::mq_send(q, &msg));
    }
    log_step("[实验十/Rust] 等子任务的退出通知\n");
    completion(q, child as u64);
    if !ordinary(q, &msg) {
        return 6;
    }
    if which == 0 && !limits(q) {
        return 7;
    }
    if which == 1 && !ordinary(spare, &msg) {
        return 6;
    }
    if which == 5 {
        log_step("[实验十/Rust] 在原队列上再启动一次\n");
        let next = launch(q);
        fact(next);
        fact((next != child) as i64);
        if next <= 0 {
            return 5;
        }
        completion(q, next as u64);
        if !ordinary(q, &msg) {
            return 6;
        }
    }
    fact(mq::oslab_rust_sys_mq_destroy(spare));
    fact(mq::oslab_rust_sys_mq_destroy(q));
    result::complete();
    0
}
oslab_app::rust_app_entry!(app_main);
#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>) -> ! {
    unsafe { oslab_app::basic::oslab_rust_sys_exit(99) }
}
