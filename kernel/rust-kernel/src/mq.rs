use crate::abi;
use crate::runtime::KernelCell;
use core::ffi::c_void;

const QUEUE_SLOTS: usize = abi::MQ_QUEUE_SLOTS as usize;
const RECORDS_PER_QUEUE: usize = abi::MQ_RECORDS_PER_QUEUE as usize;

const ZERO_RECORD: abi::oslab_mq_record = abi::oslab_mq_record {
    kind: 0,
    payload_length: 0,
    source_task_id: 0,
    completion_status: 0,
    completion_reason: 0,
    reserved_zero: 0,
    payload: [0; 64],
};

#[derive(Clone, Copy)]
struct Completion {
    owner: u64,
    child: u64,
    queued: bool,
}

#[derive(Clone, Copy)]
struct Queue {
    active: bool,
    generation: u32,
    owner: u64,
    head: u32,
    count: u32,
    records: [abi::oslab_mq_record; RECORDS_PER_QUEUE],
    /// 已预留给某个子任务的退出通知；None 表示普通队列。
    completion: Option<Completion>,
}

const EMPTY_QUEUE: Queue = Queue {
    active: false,
    generation: 0,
    owner: 0,
    head: 0,
    count: 0,
    records: [ZERO_RECORD; RECORDS_PER_QUEUE],
    completion: None,
};

static QUEUES: KernelCell<[Queue; QUEUE_SLOTS]> =
    KernelCell::new([EMPTY_QUEUE; QUEUE_SLOTS]);

fn valid_owner(owner: u64) -> bool {
    owner == 0 || crate::task::is_live(owner)
}

fn decode_queue(queue: u64) -> Result<usize, i32> {
    if queue & (1u64 << 63) != 0 {
        return Err(-22);
    }

    let generation = (queue >> 32) as u32;
    let slot = (queue & 0xffff_ffff) as usize;

    if generation == 0 || slot >= QUEUE_SLOTS {
        return Err(-22);
    }

    let ok = QUEUES.with(|queues| {
        queues[slot].active && queues[slot].generation == generation
    });

    if ok { Ok(slot) } else { Err(-43) }
}

fn valid_message(message: &abi::oslab_mq_message) -> bool {
    if message.requested_kind != 0 {
        return false;
    }
    let length = message.payload_length as usize;
    if length > abi::MQ_PAYLOAD_BYTES as usize {
        return false;
    }
    for i in length..abi::MQ_PAYLOAD_BYTES as usize {
        if message.payload[i] != 0 {
            return false;
        }
    }
    true
}

fn build_record(source: u64, message: &abi::oslab_mq_message) -> abi::oslab_mq_record {
    let mut record = ZERO_RECORD;
    let length = message.payload_length as usize;
    record.kind = abi::MQ_RECORD_KIND_ORDINARY;
    record.payload_length = message.payload_length;
    record.source_task_id = source;
    record.payload[..length].copy_from_slice(&message.payload[..length]);
    record
}

fn message_from_bytes(bytes: &[u8; core::mem::size_of::<abi::oslab_mq_message>()])
    -> abi::oslab_mq_message
{
    unsafe {
        core::ptr::read_unaligned(
            bytes.as_ptr() as *const abi::oslab_mq_message
        )
    }
}

pub fn result(rc: i64) -> Result<i64, i64> {
    if rc < 0 { Err(-rc) } else { Ok(rc) }
}

fn enqueue(slot: usize, source: u64, message: &abi::oslab_mq_message) -> i32 {
    QUEUES.with(|queues| {
        let queue = &mut queues[slot];
        if queue.completion.is_some() {
            return -16;
        }
        if queue.count as usize >= RECORDS_PER_QUEUE {
            return -11;
        }

        let index = ((queue.head + queue.count) % RECORDS_PER_QUEUE as u32) as usize;
        queue.records[index] = build_record(source, message);
        queue.count += 1;
        0
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_mq_create(owner: u64, queue: *mut u64) -> i32 {
    if queue.is_null() || (queue as usize) & 7 != 0 {
        return -22;
    }

    unsafe {
        queue.write(0);
    }

    if !valid_owner(owner) {
        return -22;
    }

    QUEUES.with(|queues| {
        for i in 0..QUEUE_SLOTS {
            let slot = &mut queues[i];
            if slot.active
                || slot.generation >= abi::MQ_QUEUE_GENERATION_MAX
            {
                continue;
            }

            let next = if slot.generation == 0 {
                abi::MQ_QUEUE_GENERATION_MIN
            } else {
                slot.generation + 1
            };

            slot.active = true;
            slot.generation = next;
            slot.owner = owner;
            slot.head = 0;
            slot.count = 0;
            slot.completion = None;

            let id = ((next as u64) << 32) | i as u64;
            unsafe {
                queue.write(id);
            }
            return 0;
        }
        -28
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn oslab_mq_destroy(owner: u64, queue: u64) -> i32 {
    if !valid_owner(owner) {
        return -22;
    }

    let slot = match decode_queue(queue) {
        Ok(slot) => slot,
        Err(rc) => return rc,
    };

    let mut cancelled = None;
    let rc = QUEUES.with(|queues| {
        let entry = &mut queues[slot];
        if entry.owner != owner {
            return -1;
        }
        cancelled = entry.completion;
        entry.active = false;
        entry.head = 0;
        entry.count = 0;
        entry.completion = None;
        0
    });

    if rc == 0 {
        crate::task::wake_all_queue_waiters(queue);
        if let Some(completion) = cancelled {
            crate::stdio::completion_cancelled(
                completion.owner,
                completion.child,
            );
        }
    }

    rc

}

fn available_completion(
    queues: &[Queue; QUEUE_SLOTS],
    owner: u64,
    queue: u64,
) -> Result<usize, i64> {
    if owner == 0 || !crate::task::is_live(owner) {
        return Err(abi::EINVAL);
    }

    if queue & (1u64 << 63) != 0 {
        return Err(abi::EINVAL);
    }
    let generation = (queue >> 32) as u32;
    let slot = (queue & 0xffff_ffff) as usize;
    if generation == 0 || slot >= QUEUE_SLOTS {
        return Err(abi::EINVAL);
    }
    let entry = &queues[slot];
    if !entry.active || entry.generation != generation {
        return Err(abi::EIDRM);
    }
    if entry.owner != owner {
        return Err(abi::EPERM);
    }
    if entry.count != 0
        || entry.completion.is_some()
        || queues
            .iter()
            .any(|other| {
                other
                    .completion
                    .is_some_and(|completion| completion.owner == owner)
            })
    {
        return Err(abi::EBUSY);
    }
    Ok(slot)
}

/// 在装入程序前检查 owner 能否把 queue 留给一次子任务退出通知。
pub fn validate_completion(owner: u64, queue: u64) -> Result<(), i64> {
    QUEUES.with(|queues| available_completion(queues, owner, queue).map(|_| ()))
}

/// 为子任务 child 预约 owner 的队列 queue，成功后才允许 child 入队。
pub fn reserve_completion(owner: u64, queue: u64, child: u64) -> Result<(), i64> {
    QUEUES.with(|queues| {
        let slot = available_completion(queues, owner, queue)?;
        if queues
            .iter()
            .any(|entry| entry.completion.is_some_and(|c| c.child == child))
        {
            return Err(abi::EBUSY);
        }
        queues[slot].completion = Some(Completion {
            owner,
            child,
            queued: false,
        });
        Ok(())
    })
}

/// 查询 child 应当把标准输入交还给谁；没有预约时返回 None。
pub fn foreground_parent(child: u64) -> Option<u64> {
    QUEUES.with(|queues| {
        queues
            .iter()
            .filter_map(|entry| entry.completion)
            .find(|completion| completion.child == child)
            .map(|completion| completion.owner)
    })
}

/// 子任务退出时按预约把完成记录写入队列，并唤醒一个等待该队列的接收者。
pub fn complete_task(child: u64, status: i32, reason: u32) {
    let queue = QUEUES.with(|queues| -> Option<u64> {
        let slot = queues.iter().position(|entry| {
            entry
                .completion
                .is_some_and(|c| c.child == child && !c.queued)
        })?;
        let entry = &mut queues[slot];
        assert!(entry.count == 0);
        let mut record = ZERO_RECORD;
        record.kind = abi::MQ_RECORD_KIND_TASK_COMPLETION;
        record.source_task_id = child;
        record.completion_status = status;
        record.completion_reason = reason;
        let index =
            ((entry.head + entry.count) % RECORDS_PER_QUEUE as u32) as usize;
        entry.records[index] = record;
        entry.count += 1;
        entry.completion.as_mut().unwrap().queued = true;
        Some(((entry.generation as u64) << 32) | slot as u64)
    });
    if let Some(queue) = queue {
        crate::task::wake_one_queue_waiter(queue);
    }
}

pub fn on_task_exit(owner: u64) {
    if owner == 0 {
        return;
    }

    let mut ids = [0u64; QUEUE_SLOTS];
    let mut cancelled = [None; QUEUE_SLOTS];
    let mut count = 0usize;

    QUEUES.with(|queues| {
        for (slot, entry) in queues.iter_mut().enumerate() {
            if entry.active && entry.owner == owner {
                ids[count] = ((entry.generation as u64) << 32) | slot as u64;
                cancelled[count] = entry.completion;
                count += 1;

                entry.active = false;
                entry.head = 0;
                entry.count = 0;
                entry.completion = None;
            }
        }
    });

    for i in 0..count {
        crate::task::wake_all_queue_waiters(ids[i]);
        if let Some(completion) = cancelled[i] {
            crate::stdio::completion_cancelled(
                completion.owner,
                completion.child,
            );
        }
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_mq_send(
    source: u64,
    queue: u64,
    message: *const abi::oslab_mq_message,
) -> i32 {
    if source != 0 && !crate::task::is_live(source) {
        return -22;
    }

    let slot = match decode_queue(queue) {
        Ok(slot) => slot,
        Err(rc) => return rc,
    };
    if QUEUES.with(|queues| queues[slot].completion.is_some()) {
        return -16;
    }

    if message.is_null() || (message as usize) & 7 != 0 {
        return -22;
    }

    let message = unsafe { core::ptr::read(message) };
    if !valid_message(&message) {
        return -22;
    }

    let rc = enqueue(slot, source, &message);
    if rc == 0 {
        crate::task::wake_one_queue_waiter(queue);
    }
    rc
}

pub fn sys_create(owner: u64) -> i64 {
    let mut queue: u64 = 0;
    let rc = unsafe { oslab_mq_create(owner, &raw mut queue) };
    if rc == 0 { queue as i64 } else { rc as i64 }
}

pub fn sys_send(
    space: *mut c_void,
    source: u64,
    queue: u64,
    user_pointer: u64,
) -> i64 {
    if source == 0 || !crate::task::is_live(source) {
        return -22;
    }

    let slot = match decode_queue(queue) {
        Ok(slot) => slot,
        Err(rc) => return rc as i64,
    };

    if QUEUES.with(|queues| queues[slot].completion.is_some()) {
        return -16;
    }

    let pointer = user_pointer as usize;
    if let Err(errno) = crate::task::validate_user_read(
        space,
        pointer,
        core::mem::size_of::<abi::oslab_mq_message>(),
    ) {
        return -errno;
    }

    let mut bytes = [0u8; core::mem::size_of::<abi::oslab_mq_message>()];
    if let Err(errno) = crate::task::copy_from_user(space, pointer, &mut bytes) {
        return -errno;
    }

    let message = message_from_bytes(&bytes);
    if !valid_message(&message) {
        return -22;
    }

    let rc = enqueue(slot, source, &message);
    if rc == 0 {
        crate::task::wake_one_queue_waiter(queue);
    }
    rc as i64
}

pub fn sys_recv(
    space: *mut c_void,
    queue: u64,
    user_pointer: u64,
) -> i64 {
    let pointer = user_pointer as usize;

    loop {
        let slot = match decode_queue(queue) {
            Ok(slot) => slot,
            Err(rc) => return rc as i64,
        };

        if let Err(errno) = crate::task::validate_user_write(
            space,
            pointer,
            core::mem::size_of::<abi::oslab_mq_record>(),
        ) {
            return -errno;
        }

        let record = QUEUES.with(|queues| -> Result<abi::oslab_mq_record, i32> {
            let entry = &queues[slot];
            if entry.count == 0 {
                return Err(-11);
            }
            Ok(entry.records[entry.head as usize])
        });

        match record {
            Ok(record) => {
                let bytes = unsafe {
                    core::slice::from_raw_parts(
                        &record as *const abi::oslab_mq_record as *const u8,
                        core::mem::size_of::<abi::oslab_mq_record>(),
                    )
                };

                if let Err(errno) = crate::task::copy_to_user(space, pointer, bytes) {
                    return -errno;
                }

                QUEUES.with(|queues| {
                    let entry = &mut queues[slot];
                    if record.kind == abi::MQ_RECORD_KIND_TASK_COMPLETION {
                        entry.completion = None;
                    }
                    entry.head = (entry.head + 1) % RECORDS_PER_QUEUE as u32;
                    entry.count -= 1;
                });

                return 0;
            }
            Err(-11) => {
                // 先检查空队，再登记等待并切回调度器。
                crate::task::block_on_queue(queue);
            }
            Err(rc) => return rc as i64,
        }
    }
}

pub fn sys_destroy(owner: u64, queue: u64) -> i64 {
    oslab_mq_destroy(owner, queue) as i64
}