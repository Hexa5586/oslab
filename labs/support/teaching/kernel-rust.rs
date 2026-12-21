// SPDX-License-Identifier: MIT
// 在内核里装载并试跑随课程提供的用户程序。
extern crate alloc;
use alloc::{string::String, vec, vec::Vec};
use core::ffi::CStr;
use crate::lab_api as api;

/// 按课程输入名称找 ELF，创建一个任务，暂不调度。
///
/// - `name`  带结尾 NUL 的完整目录项名，例如 `c"teaching/services.elf"`。
/// - `args`  传 `&[]` 创建无参任务。否则传入 1 到 32 项，含程序名。每项最多 255 字节，内容中不能有 NUL。
///   内核另为每项补一个 NUL，所有字符串连同 NUL 合计最多 4096 字节。
///
/// 成功返回 `Ok(任务号)`。名称不存在、文件为空或复制失败返回 `Err(-22)`，其他创建错误按原码返回。
///
/// # Safety
/// 所需服务已经就绪。内核必须在创建函数返回前复制所需内容，此后辅助函数会释放 ELF 和参数数组。
pub unsafe fn create(name: &CStr, args: &[&str]) -> Result<u64, i32> {
    let mut bytes = 0;
    for i in 0..unsafe { api::oslab_course_input_count() } {
        if unsafe { CStr::from_ptr(api::oslab_course_input_name(i)) } == name {
            bytes = unsafe { api::oslab_course_input_size(i) };
            break;
        }
    }
    if bytes == 0 {
        return Err(-22);
    }
    let mut elf = vec![0u8; bytes];
    let copied =
        unsafe { api::oslab_course_input_copy(name.as_ptr(), elf.as_mut_ptr().cast(), bytes) };
    if copied != bytes as i64 {
        return Err(-22);
    }
    let mut task = 0;
    let rc = if args.is_empty() {
        unsafe { api::oslab_task_create(elf.as_ptr(), bytes as u64, &mut task) }
    } else {
        let views: Vec<api::OslabArgument> = args
            .iter()
            .map(|arg| api::OslabArgument {
                bytes: arg.as_ptr(),
                length: arg.len() as u64,
            })
            .collect();
        unsafe {
            api::oslab_task_create_args(
                elf.as_ptr(),
                bytes as u64,
                views.len() as u64,
                views.as_ptr(),
                &mut task,
            )
        }
    };
    if rc == 0 { Ok(task) } else { Err(rc) }
}

/// 把队列号转换成可用作一个参数的十进制字符串。
///
/// - `value`  取整个 `u64` 范围，包括 0。
///
/// 返回 1 到 20 个十进制数字，不含结尾零字节。
pub fn decimal(value: u64) -> String {
    alloc::format!("{value}")
}

/// 在没有其他任务的内核里试跑一组程序，核对结果并回收已创建的任务和队列。
///
/// - `mode`  区分大小写的试跑名，不带末尾的零字节。
///   可选 `hello`、`cat`、`cat-notes`、`frame`、`heap`、`yield`、`timer`、`sleep`、`read`、
///   `files`、`files-rw`、`ls`、`stat-notes`、`rename-notes`、`mq-fifo`、`mq`、`install-play` 或 `graphics`。
///
/// 步骤及退出结果均符合预期返回 `Ok(())`，未知名称返回 `Err(-22)`，退出状态不符返回 `Err(-1)`。有多个错误时保留第一个。
///
/// `cat` 故意不给文件名，预期退出值是 2，其他模式预期为 0。
///
/// # Safety
/// 先准备所选程序需要的内核服务。`read` 需要从终端输入一个字节。
pub unsafe fn run(mode: &str) -> Result<(), i32> {
    let cat = c"lab11-integration/assets/cat.elf";
    // cat 缺少参数时打印用法并 exit(2)。
    let expected = if mode == "cat" { 2 } else { 0 };
    let mut tasks = Vec::new();
    let mut queues = Vec::new();
    let mut result = (|| -> Result<(), i32> {
        let check = |rc| if rc == 0 { Ok(()) } else { Err(rc) };
        match mode {
            "cat" => tasks.push(unsafe { create(cat, &[]) }?),
            "cat-notes" => tasks.push(unsafe { create(cat, &["cat", "notes"]) }?),
            "hello" => {
                tasks.push(unsafe { create(c"teaching/hello-rust.elf", &[]) }?);
            }
            "frame" => {
                tasks.push(unsafe { create(c"teaching/graphics.elf", &["graphics", "frame"]) }?);
            }
            "heap" | "files" | "install-play" | "graphics" => {
                let name = match mode {
                    "files" => c"teaching/files.elf",
                    "graphics" => c"teaching/graphics.elf",
                    "install-play" => c"teaching/install-play.elf",
                    _ => c"teaching/services.elf",
                };
                tasks.push(unsafe { create(name, &[]) }?);
            }
            // 直接创建带参任务，不依赖下一章的 spawn。
            "ls" => tasks.push(unsafe { create(c"teaching/ls.elf", &["ls", "-l"]) }?),
            "stat-notes" => tasks.push(unsafe { create(c"teaching/stat.elf", &["stat", "notes"]) }?),
            "rename-notes" => tasks.push(unsafe {
                create(c"teaching/mv.elf", &["mv", "notes", "hello.txt"])
            }?),
            "files-rw" => {
                tasks.push(unsafe { create(c"teaching/files.elf", &["files", "readback"]) }?);
            }
            "mq-fifo" => {
                tasks
                    .push(unsafe { create(c"teaching/services.elf", &["services", "mq-fifo"]) }?);
            }
            "mq" => {
                // 先让接收者运行一回合，再创建发送者。
                for _ in 0..2 {
                    let mut queue = 0;
                    check(unsafe { api::oslab_mq_create(0, &mut queue) })?;
                    queues.push(queue);
                }
                let request = decimal(queues[0]);
                let reply = decimal(queues[1]);
                tasks.push(unsafe {
                    create(
                        c"teaching/services.elf",
                        &["services", "mq-recv", &request, &reply],
                    )
                }?);
                check(unsafe { api::oslab_task_run_once() })?;
                tasks.push(unsafe {
                    create(
                        c"teaching/services.elf",
                        &["services", "mq-send", &request, &reply],
                    )
                }?);
            }
            "yield" | "timer" | "sleep" | "read" => {
                tasks
                    .push(unsafe { create(c"teaching/services.elf", &["services", mode, "A"]) }?);
                let companion = if mode == "sleep" { "timer" } else { mode };
                tasks.push(unsafe {
                    create(c"teaching/services.elf", &["services", companion, "B"])
                }?);
                if mode == "read" {
                    check(unsafe { api::oslab_task_set_stdin_owner(tasks[0]) })?;
                }
                check(unsafe { api::oslab_task_run_once() })?;
            }
            _ => return Err(-22),
        }
        check(unsafe { api::oslab_task_run() })
    })();
    if result.is_err() {
        // 先让等输入或等消息的任务离开等待，随后才能回收。
        if mode == "read" && tasks.len() == 2 {
            let _ = unsafe { api::oslab_task_set_stdin_owner(0) };
        }
        for queue in queues.drain(..) {
            let _ = unsafe { api::oslab_mq_destroy(0, queue) };
        }
    }
    for task in tasks {
        let (mut status, mut reason) = (0, 0);
        let rc = unsafe { api::oslab_task_join(task, &mut status, &mut reason) };
        let _ = crate::console::oslab_println!(
            "[{}] join={} reason={} status={}",
            mode,
            rc,
            reason,
            status
        );
        if result.is_ok() && rc != 0 {
            result = Err(rc);
        }
        if result.is_ok() && (status != expected || reason != 1) {
            result = Err(-1);
        }
    }
    for queue in queues {
        let rc = unsafe { api::oslab_mq_destroy(0, queue) };
        if result.is_ok() && rc != 0 {
            result = Err(rc);
        }
    }
    result
}
