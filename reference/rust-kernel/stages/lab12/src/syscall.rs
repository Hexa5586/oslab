//! 用户把调用号留在 a7。回到用户程序时，它要在 a0 里看到结果。

use crate::{abi, task, trap::TrapFrame};

/// 处理已确认来自 U 态的 ecall。`frame` 保存调用号 a7、参数寄存器和返回地址。
/// 能返回用户态的调用都会越过 ecall，将成功值或负错误码写回 a0，未知调用号返回 `-ENOSYS`。
/// 主动退出的任务不会返回。主动让出或读取设备事件时，先写好返回值再让调度器切换任务。
pub fn dispatch(frame: &mut TrapFrame) {
    // x[17] 对应 a7，x[10] 起依次为 a0、a1 等。先读参数，最后才用结果覆盖原来的 a0。
    let number = frame.x[17];
    let [a0, a1, a2, a3, a4] = frame.x[10..15].try_into().unwrap();
    // ecall 占 4 字节。即使调用号未知，返回时也要越过它。
    frame.sepc += 4;
    let result = match number {
        // brk 直接返回实际堆尾。请求地址不合法或分配失败时保留原堆尾，不能改成负错误码。
        abi::SYS_BRK => Ok(task::with_current_program(|p| p.space.brk(a0))),
        // 任务只保留低八位。实验三直接进入用户态的退出值在 user_entry.rs 里处理。
        abi::SYS_EXIT => task::exit_current_with_status(a0 as u8 as i32),
        // 这里只准备 yield 的成功值。要等它写入陷阱帧，才能真正切换任务。
        abi::SYS_YIELD => Ok(0),
        abi::SYS_READ => crate::stdio::read_stdin(a0, a1, a2),
        abi::SYS_WRITE => crate::stdio::write(a0, a1, a2),
        // 只有当前任务才可以登记定时等待。没有任务上下文的请求会落入下方的未知调用分支。
        abi::SYS_SLEEP if task::current_id().is_some() => crate::sleep::sleep(frame).map(|_| 0),
        // 同一类调用共用入口，具体参数所指的用户内存在各服务中按当前地址空间检查。
        abi::SYS_MQ_CREATE..=abi::SYS_MQ_DESTROY => crate::mq::dispatch(number, a0 as u64, a1),
        // 基础操作和扩展操作占用两段调用号，只将这两段交给文件系统。
        abi::SYS_FILE_CREATE..=abi::SYS_FILE_WRITE
        | abi::SYS_FILE_NEXT..=abi::SYS_FILE_RENAME => {
            crate::minifs_user::dispatch(number, [a0, a1, a2, a3])
        }
        // 启动程序还要读取 a4 中的完成队列号，因此直接把保存的寄存器帧交给它。
        abi::SYS_SPAWN => crate::spawn::spawn(frame).map(|id| id as usize),
        abi::SYS_DISPLAY_SUBMIT => crate::display_submit::dispatch([a0, a1, a2, a3, a4]),
        abi::SYS_INPUT_READ => crate::input::dispatch([a0, a1, a2]),
        _ => Err(abi::ENOSYS),
    };

    // 内部函数用正的错误号。写入 a0 时取负，成功值保持原样。
    frame.x[10] = result.unwrap_or_else(|errno| (-errno as isize) as usize);
    // 先写好返回值再换栈。等任务恢复，汇编会从这个帧还原 a0。
    // 读取设备事件后也让出一次处理器，避免持续轮询的任务独占执行时间。
    if matches!(number, abi::SYS_YIELD | abi::SYS_INPUT_READ) {
        task::yield_current();
    }
}
