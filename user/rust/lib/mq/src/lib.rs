// SPDX-License-Identifier: MIT
#![no_std]

//! 用户发送的是 Message，接收的是 Record。后者还可以携带子任务的退出通知。

pub use oslab_abi::{oslab_mq_message as Message, oslab_mq_record as Record};

/// 父任务从一条完成记录里读出的三个值。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct CompletionEvent {
    pub task_id: u64,
    pub status: i32,
    pub reason: u32,
}

/// 从手中的记录提取完成通知，不再访问队列。
///
/// - `record`  一条成功接收的完整记录。
///
/// 完成记录返回 `Some(事件)`，其他种类返回 `None`。调用者还须核对任务号、结束原因和状态。
pub fn completion_event(record: &Record) -> Option<CompletionEvent> {
    if record.kind != oslab_abi::MQ_RECORD_KIND_TASK_COMPLETION {
        return None;
    }
    Some(CompletionEvent {
        task_id: record.source_task_id,
        status: record.completion_status,
        reason: record.completion_reason,
    })
}

#[cfg(target_arch = "riscv64")]
#[inline(always)]
unsafe fn invoke(number: usize, a0: u64, a1: u64) -> i64 {
    let mut result = a0;
    unsafe {
        core::arch::asm!(
            "ecall",
            inlateout("a0") result,
            in("a1") a1,
            in("a2") 0_u64, in("a3") 0_u64, in("a4") 0_u64,
            in("a5") 0_u64, in("a6") 0_u64,
            in("a7") number,
            options(nostack),
        );
    }
    result as i64
}

#[cfg(not(target_arch = "riscv64"))]
compile_error!("oslab-mq requires RV64");

/// 为当前任务创建空队列，选取编号最小的可用槽。
///
/// 成功返回正的 64 位队列号，低 32 位是 0 到 15 的槽号，高位含从 1 开始的代次。没有可用槽时返回 `-28`。
///
/// 先确认返回值为正，再保存完整编号。队列最多容纳 16 条记录。
#[unsafe(no_mangle)]
#[inline(never)]
pub extern "C" fn oslab_rust_sys_mq_create() -> i64 {
    unsafe { invoke(oslab_abi::SYS_MQ_CREATE, 0, 0) }
}

/// 发送一条普通消息，队列已满时立即返回，不等待接收者。
///
/// - `queue_id`  目标队列的完整正编号，必须保留代次。持有有效编号即可发送。
/// - `message`  指向一整条 72 字节请求。`requested_kind` 为 0，正文为 0 到 64 字节，未用字节全部填零。
///
/// 成功返回 0，原数组可以复用。内容非法返回 `-22`，队满返回 `-11`，队列已预约完成通知返回 `-16`。
/// 编号编码非法返回 `-22`，编号已失效返回 `-43`。
///
/// # Safety
/// 调用期间保证 `message` 所指的整条请求可读且不被修改。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_mq_send(queue_id: u64, message: *const Message) -> i64 {
    unsafe { invoke(oslab_abi::SYS_MQ_SEND, queue_id, message as u64) }
}

/// 等待并取出队首的一条完整记录，调用者不必是创建者。
///
/// - `queue_id`  有效的完整队列号，不能只传槽号。
/// - `record`（写出）  可写的 96 字节记录，按 8 字节对齐。普通消息的种类为 1，完成记录的种类为 2。
///
/// 成功返回 0 并移除队首。队列为空就等待，等待期间被删除返回 `-43`。写出失败不取走记录。
///
/// # Safety
/// 直到返回都要保留完整的可写区，等待时也不能把它另作他用。成功后再读取这条记录。
#[unsafe(no_mangle)]
#[inline(never)]
pub unsafe extern "C" fn oslab_rust_sys_mq_recv(queue_id: u64, record: *mut Record) -> i64 {
    unsafe { invoke(oslab_abi::SYS_MQ_RECV, queue_id, record as u64) }
}

/// 删除自己的队列，丢弃未领记录并唤醒等待者。
///
/// - `queue_id`  由当前任务创建的完整队列号，须包含原代次。
///
/// 成功返回 0，旧编号失效。不是所有者返回 `-1`，编码非法返回 `-22`，编号已失效返回 `-43`。
///
/// 有未领通知时一并取消。仍在运行的子任务不会被终止。
#[unsafe(no_mangle)]
#[inline(never)]
pub extern "C" fn oslab_rust_sys_mq_destroy(queue_id: u64) -> i64 {
    unsafe { invoke(oslab_abi::SYS_MQ_DESTROY, queue_id, 0) }
}

/// 构造一条普通消息，未使用的载荷字节清零。
///
/// - `payload`  0 到 64 字节。允许空切片和零字节，不添加字符串结束符。
///
/// 成功返回 `Ok(消息)`，超长返回 `Err(-22)`，不会截短发送。
pub fn ordinary_message(payload: &[u8]) -> Result<Message, i64> {
    if payload.len() > oslab_abi::MQ_PAYLOAD_BYTES as usize {
        return Err(-oslab_abi::EINVAL);
    }
    let mut message = Message {
        requested_kind: 0,
        payload_length: payload.len() as u32,
        payload: [0; oslab_abi::MQ_PAYLOAD_BYTES as usize],
    };
    message.payload[..payload.len()].copy_from_slice(payload);
    Ok(message)
}

/// 借用一条完整的消息，送入队尾。
///
/// - `queue_id`  包含代次的有效队列号，不能只传槽号。
/// - `message`  可用 [`ordinary_message`] 构造。正文最多 64 字节，未用部分须为零。
///
/// 成功返回 0。满队列返回 `-11`，预约完成通知的队列返回 `-16`，其他错误也为负数。
pub fn mq_send(queue_id: u64, message: &Message) -> i64 {
    unsafe { oslab_rust_sys_mq_send(queue_id, message) }
}

/// 取出队首的一条完整记录，队列为空时等待。
///
/// - `queue_id`  包含代次的有效队列号，不能只传槽号。
/// - `record`（写出）  用于接收记录的独占借用。成功后用 [`completion_event`] 区分完成通知与普通消息。
///
/// 成功返回 0。等待时队列被删除返回 `-43`，其他错误也为负数。失败不取走队首。
pub fn mq_recv(queue_id: u64, record: &mut Record) -> i64 {
    unsafe { oslab_rust_sys_mq_recv(queue_id, record) }
}
