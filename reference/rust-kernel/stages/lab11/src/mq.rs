//! 消息进 records，等消息的任务号进 waiters。接收者醒来后还得重看队首，
//! 因为它等 CPU 的这段时间，别人也可能来收。

use crate::{abi, runtime::KernelCell, task, user_copy};
use alloc::collections::VecDeque;

/// 发送方提供的 72 字节请求。只有长度和载荷由发送方选择，`requested_kind` 必须填 0。
type Message = abi::oslab_mq_message;
/// 接收方读到的 96 字节记录。普通消息和内核生成的完成通知共用这种布局。
type Record = abi::oslab_mq_record;
/// 全内核可分配的队列槽数，槽号从 0 开始且小于该值。
const SLOTS: usize = abi::MQ_QUEUE_SLOTS as usize;
/// 按槽号索引的定长队列表。槽可以复用，旧编号会被代次检查拒绝。
type Queues = [Queue; SLOTS];
/// 一次完成通知的预约。内核可能先回收孩子，父任务稍后才读记录，因此只保留任务号，退出结果另存入队列。
#[derive(Clone, Copy)]
struct Completion {
    /// 持有队列的父任务号。同一父任务同时至多有一条尚未解除的预约。
    owner: u64,
    /// 将来报告退出结果的子任务号，独立于可能被复用的任务槽号。
    child: u64,
    /// 完成记录是否已投递。投递后仍保留预约，直到成功接收或队列被删除。
    queued: bool,
}

/// 队列表的一个槽。消息和阻塞的接收者分别排队，队列被删除时只保留代次供后续分配使用。
struct Queue {
    /// 已经分配过的次数。首次分配从 0 增为 1，达到 31 位上限后不再复用。
    generation: u32,
    /// 队列创建者。`None` 是空槽，`Some(0)` 表示由内核创建。
    owner: Option<u64>,
    /// 先发先收的记录副本，最多容纳 `MQ_RECORDS_PER_QUEUE` 条，成功写给用户才移除队首。
    records: VecDeque<Record>,
    /// 按阻塞先后保存任务号。同一任务只登记一次，每投递一条记录最多取出一个等待者。
    waiters: VecDeque<u64>,
    /// `Some` 表示专供一个孩子的完成通知使用，此时即使记录为空也拒绝普通发送。
    completion: Option<Completion>,
}

impl Queue {
    /// 开机时的空槽，没有所有者、待收记录或等待者。删除时须保留代次，不能直接用它覆盖旧槽。
    const EMPTY: Self = Self {
        generation: 0,
        owner: None,
        records: VecDeque::new(),
        waiters: VecDeque::new(),
        completion: None,
    };

    /// 将本队列的代次和已核实的下标 `slot` 编为正队列号。第 32 到 62 位存放代次，低 32 位存放槽号。
    fn id(&self, slot: usize) -> u64 {
        // 先扩宽再左移，避免在 32 位整数中移掉整个代次字段。
        (u64::from(self.generation) << 32) | slot as u64
    }

    /// 将一条完整的 `record` 放在队尾。成功返回应唤醒的任务号，没人等待时返回 `Ok(None)`。
    /// 队满返回 `EAGAIN`，记录和等待表都保持原状。调用者归还队列表后再唤醒任务。
    fn publish(&mut self, record: Record) -> Result<Option<u64>, i64> {
        if self.records.len() == abi::MQ_RECORDS_PER_QUEUE as usize {
            return Err(abi::EAGAIN);
        }
        // 从等待表取走任务号只表示可以唤醒。记录仍留在队列中，直到有人成功接收。
        self.records.push_back(record);
        Ok(self.waiters.pop_front())
    }
}

/// 所有任务共用的队列表。只在短操作中借用，在唤醒、阻塞或切换任务之前要先结束借用。
static QUEUES: KernelCell<Queues> = KernelCell::new([const { Queue::EMPTY }; SLOTS]);

/// 核对 `id` 是否仍指向 `queues` 中创建时的队列。成功返回槽号，编码非法返回 `EINVAL`，
/// 队列已删除或槽被重新分配返回 `EIDRM`。
fn live(queues: &Queues, id: u64) -> Result<usize, i64> {
    // 低半部用作数组下标，先在索引前检查范围。代次 0 从未分配，最高位为 1 的编号会和负错误码冲突。
    let slot = id as u32 as usize;
    let generation = (id >> 32) as u32;
    if slot >= SLOTS || generation == 0 || generation > abi::MQ_QUEUE_GENERATION_MAX {
        return Err(abi::EINVAL);
    }
    let q = &queues[slot];
    if q.owner.is_none() || q.generation != generation {
        return Err(abi::EIDRM);
    }
    Ok(slot)
}

/// 为已核实的 `owner` 分配空队列，内核使用任务号 0。优先使用最低槽号。
/// 成功返回含新代次的队列号，无空槽可用时返回 `ENOSPC`。
fn create(owner: u64) -> Result<u64, i64> {
    QUEUES.with(|queues| {
        // 即使槽空闲，代次用尽也不能再选。若回绕到 1，最早的旧编号会重新生效。
        let (slot, q) = queues
            .iter_mut()
            .enumerate()
            .find(|(_, q)| q.owner.is_none() && q.generation < abi::MQ_QUEUE_GENERATION_MAX)
            .ok_or(abi::ENOSPC)?;
        q.generation += 1;
        q.owner = Some(owner);
        Ok(q.id(slot))
    })
}

/// 以 `owner` 身份删除 `id` 指定的队列，丢弃未读记录并唤醒所有等待者。
/// 成功返回 `Ok(())`，编号非法、队列已删除、非创建者分别返回 `EINVAL`、`EIDRM`、`EPERM`。
fn destroy(owner: u64, id: u64) -> Result<(), i64> {
    let (waiters, binding) = QUEUES.with(|queues| {
        let slot = live(queues, id)?;
        let q = &mut queues[slot];
        if q.owner != Some(owner) {
            return Err(abi::EPERM);
        }
        // 先清除所有者，使等待者重查旧编号时得到 EIDRM。保留代次供下次创建时递增。
        q.owner = None;
        q.records.clear();
        // 移走等待表和预约，将原位置恢复为空。后面通知调度器时已归还队列表。
        Ok((core::mem::take(&mut q.waiters), q.completion.take()))
    })?;
    for waiter in waiters {
        task::wake(waiter);
    }
    // 预约随队列取消，也要让前台输入的管理代码判断能否把标准输入交还父任务。
    if let Some(c) = binding {
        crate::stdio::completion_cancelled(c.owner, c.child);
    }
    Ok(())
}

/// 清理退出的 `owner` 留下的队列关系。它可能创建了甲队列，又在等乙队列。
/// 删除甲，在乙中只撤掉自己的等待，其他任务仍可继续使用乙。
pub fn on_task_exit(owner: u64) {
    let mut ids = [None; SLOTS];
    QUEUES.with(|queues| {
        // 先遍历整张表，移除退出者的等待，同时记下它拥有的队列号。
        for (slot, q) in queues.iter_mut().enumerate() {
            q.waiters.retain(|id| *id != owner);
            if q.owner == Some(owner) {
                ids[slot] = Some(q.id(slot));
            }
        }
    });
    // destroy 也会借用 QUEUES，因此要等上面的闭包退出后，才逐个删除记下的队列。
    for id in ids.into_iter().flatten() {
        destroy(owner, id).expect("退出时删除自己创建的队列");
    }
}

/// 只检查 `queues` 中 `id` 所指的槽能否由 `owner` 预约，成功返回槽号且不修改队列。
/// 沿用编号检查的错误，非创建者返回 `EPERM`，非空或存在冲突预约返回 `EBUSY`。
fn available(queues: &Queues, owner: u64, id: u64) -> Result<usize, i64> {
    let slot = live(queues, id)?;
    let q = &queues[slot];
    if q.owner != Some(owner) {
        return Err(abi::EPERM);
    }
    // 即使本槽空闲，父任务也可能在另一个槽中留有尚未领走的通知，必须检查整张表。
    if !q.records.is_empty()
        || q.completion.is_some()
        || queues
            .iter()
            .filter_map(|q| q.completion)
            .any(|c| c.owner == owner)
    {
        return Err(abi::EBUSY);
    }
    Ok(slot)
}

/// 在装入程序前检查父任务 `owner` 是否可以预约队列 `id`。
/// 可用返回 `Ok(())`，失败沿用 `available` 的正错误号。这里不占用队列，装载失败时无需撤销。
pub fn validate_completion(owner: u64, id: u64) -> Result<(), i64> {
    // 这时还没有子任务号，检查通过也不把槽号带出借用范围。真正预约时会重新检查。
    QUEUES.with(|queues| available(queues, owner, id).map(|_| ()))
}

/// 给父任务 `owner` 的队列 `id` 预约子任务 `child` 的退出通知，成功返回 `Ok(())`。
/// S 态可以直接关联已就绪的孩子，spawn 则在装好程序后、孩子入队前调用。
/// 队列不合格时返回资格检查的错误，孩子已有预约返回 `EBUSY`。失败时不改变原预约。
pub fn reserve_completion(owner: u64, id: u64, child: u64) -> Result<(), i64> {
    QUEUES.with(|queues| {
        let slot = available(queues, owner, id)?;
        // 父任务和队列已通过检查。再核对孩子，确保同一个退出结果只会向一条队列报告。
        if queues
            .iter()
            .filter_map(|q| q.completion)
            .any(|c| c.child == child)
        {
            return Err(abi::EBUSY);
        }
        // 先建立关联，孩子尚未退出，记录仍为空。这时就要阻止普通发送占用队列。
        queues[slot].completion = Some(Completion {
            owner,
            child,
            queued: false,
        });
        Ok(())
    })
}

/// 查询 `child` 应当把标准输入交还给谁。返回尚有预约的父任务号，父任务已退出或取消了通知则返回 `None`。
pub fn foreground_parent(child: u64) -> Option<u64> {
    QUEUES.with(|queues| {
        queues
            // 每个孩子最多关联一个槽。跳过没有预约的队列，从剩余关联中取出父任务号。
            .iter()
            .filter_map(|q| q.completion)
            .find(|c| c.child == child)
            .map(|c| c.owner)
    })
}

/// 为 `child` 投递一次完成记录。`reason` 区分主动退出和用户异常，`status` 分别取退出参数的低八位或 -1。
/// 没有预约或已投递时直接结束，成功入队可唤醒一名接收者。领走通知前仍禁止普通消息占用队列。
pub fn complete_task(child: u64, status: i32, reason: u32) {
    let waiter = QUEUES.with(|queues| {
        // 闭包返回 Option。找不到未投递的关联时，问号使闭包返回 None，外层也就不唤醒任务。
        let q = queues
            .iter_mut()
            .find(|q| q.completion.is_some_and(|c| c.child == child && !c.queued))?;
        // 预约时队列为空，之后不能发送普通消息，因此必定有空位。退出结果按值保存，不再依赖任务槽。
        assert!(q.records.is_empty());
        let record = Record {
            kind: abi::MQ_RECORD_KIND_TASK_COMPLETION,
            payload_length: 0,
            source_task_id: child,
            completion_status: status,
            completion_reason: reason,
            reserved_zero: 0,
            payload: [0; abi::MQ_PAYLOAD_BYTES as usize],
        };
        // 记录已投递和预约已解除是两个时刻。接收成功才会把 completion 设回 None。
        q.completion.as_mut().unwrap().queued = true;
        q.publish(record).expect("空队列已为孩子预留位置")
    });
    if let Some(id) = waiter {
        task::wake(id);
    }
}

/// 以 `source` 为来源向队列 `id` 发送一条普通消息。`request` 在检查队列号和预约状态后才读取请求，
/// 可以来自内核，也可以从用户空间复制。成功入队返回 `Ok(())`，最多唤醒一名接收者。
/// 编号和复制错误原样传递，预约中返回 `EBUSY`，格式非法返回 `EINVAL`，队满返回 `EAGAIN`。
fn send(source: u64, id: u64, request: impl FnOnce() -> Result<Message, i64>) -> Result<(), i64> {
    let waiter = QUEUES.with(|queues| {
        let slot = live(queues, id)?;
        let q = &mut queues[slot];
        if q.completion.is_some() {
            return Err(abi::EBUSY);
        }
        // 推迟取请求可以先报告队列本身的错误。有效前缀允许包含零，末尾补齐部分则必须全为零。
        let message = request()?;
        let length = message.payload_length as usize;
        if message.requested_kind != 0
            || length > message.payload.len()
            || message.payload[length..].iter().any(|&b| b != 0)
        {
            return Err(abi::EINVAL);
        }
        // 用户无法指定记录类型或冒充其他任务。完成状态、原因和保留位都由内核置零。
        q.publish(Record {
            kind: abi::MQ_RECORD_KIND_ORDINARY,
            payload_length: message.payload_length,
            source_task_id: source,
            completion_status: 0,
            completion_reason: 0,
            reserved_zero: 0,
            payload: message.payload,
        })
    })?;
    // 退出闭包后已经归还队列表，才把最早登记的接收者交给调度器。
    if let Some(id) = waiter {
        task::wake(id);
    }
    Ok(())
}

/// 从当前任务的用户地址 `ptr` 复制一份发送请求，返回按 ABI 解码的内核副本。
/// 地址可能未对齐或跨页，回绕或不可读时返回复制层的正错误号。请求内容留给 `send` 校验。
fn user_message(ptr: usize) -> Result<Message, i64> {
    // 先按字节复制全部请求。内核数组的对齐也只有一个字节，最后要用 read_unaligned 读结构体。
    let mut bytes = [0; core::mem::size_of::<Message>()];
    task::with_current_space(|s| user_copy::copy_in(s, ptr, &mut bytes))
        .map_err(user_copy::Error::errno)?;
    // Message 只含无符号整数和字节数组，任意位模式都有效。
    Ok(unsafe { bytes.as_ptr().cast::<Message>().read_unaligned() })
}

/// 让当前任务 `receiver` 从队列 `id` 接收一条记录，写到用户地址 `ptr`，成功返回 `Ok(())`。
/// 队列为空会阻塞。队列号或目的区有误时返回正错误号，等待期间被删除则返回 `EIDRM`。
/// 写出失败时不取走队首，下一次仍可重试。
fn receive(receiver: u64, id: u64, ptr: usize) -> Result<(), i64> {
    // 即使队列为空，也必须在阻塞前验证能写入一条完整记录，避免坏地址让调用者一直等。
    QUEUES.with(|queues| live(queues, id))?;
    task::with_current_space(|space| {
        user_copy::validate(
            space,
            ptr,
            core::mem::size_of::<Record>(),
            user_copy::Direction::WriteToUser,
        )
    })
    .map_err(user_copy::Error::errno)?;

    loop {
        let delivered = QUEUES.with(|queues| -> Result<bool, i64> {
            // 每次醒来都重新核对代次和队首。队列可能已被删除，消息也可能已被另一个任务取走。
            let slot = live(queues, id)?;
            let q = &mut queues[slot];
            let Some(record) = q.records.front() else {
                // 只把任务号登记一次。返回 false 后先结束借用，再由外层阻塞当前任务。
                if !q.waiters.contains(&receiver) {
                    q.waiters.push_back(receiver);
                }
                return Ok(false);
            };

            // ABI 指定的各字段正好占满 96 字节。保持队首不动，直到最后一字节也写成功。
            let bytes = unsafe {
                core::slice::from_raw_parts(
                    core::ptr::from_ref(record).cast(),
                    core::mem::size_of::<Record>(),
                )
            };
            task::with_current_space(|s| user_copy::copy_out(s, ptr, bytes))
                .map_err(user_copy::Error::errno)?;
            // 通知已经完整写给接收者，这时解除预约，普通消息才能再次进入这个队列。
            if record.kind == abi::MQ_RECORD_KIND_TASK_COMPLETION {
                let c = q.completion.take().unwrap();
                assert!(c.queued && c.child == record.source_task_id);
            }
            q.records.pop_front();
            Ok(true)
        })?;
        if delivered {
            return Ok(());
        }
        // 单核，陷阱处理期间 SIE 关闭。从登记到阻塞之间，没有别的任务能插进来发消息。
        // 归还队列表以后才切栈，发送者才能借到同一张表。
        task::block_current(id);
    }
}

/// 用 `owner` 的身份创建空队列，0 表示内核。成功返回 0 并把队列号写入 `out`。
/// 空指针或无效任务号返回 `-EINVAL`，没有可用槽返回 `-ENOSPC`，失败时非空输出保持为 0。
///
/// # Safety
/// `out` 非空时须指向内核中一处对齐、可独占写入的 `u64`，调用期间保持有效。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_mq_create(owner: u64, out: *mut u64) -> i32 {
    if out.is_null() {
        return -abi::EINVAL as i32;
    }
    // 先按调用约定清空有效输出，成功分配后才用正队列号覆盖它。
    unsafe { out.write(0) };
    if owner != 0 && !task::is_live(owner) {
        return -abi::EINVAL as i32;
    }
    match create(owner) {
        Ok(id) => {
            unsafe { out.write(id) };
            0
        }
        Err(e) => -e as i32,
    }
}

/// 用 `owner` 的身份删除 `id` 指向的队列，内核创建的队列传 0。成功返回 0 并唤醒所有等待者。
/// 身份或编号非法、队列过期、权限不足分别返回 `-EINVAL`、`-EIDRM`、`-EPERM`。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_mq_destroy(owner: u64, id: u64) -> i32 {
    // 已经退出但尚未回收的任务仍有编号，这里只接受存活任务或内核。
    if owner != 0 && !task::is_live(owner) {
        return -abi::EINVAL as i32;
    }
    destroy(owner, id).map_or_else(|e| -e as i32, |_| 0)
}

/// 把 `message` 指向的内核请求发往队列 `id`。`source` 为存活任务号或表示内核的 0。成功返回 0。
/// 身份、编号或消息非法返回 `-EINVAL`，队列过期、已预约、已满分别返回 `-EIDRM`、`-EBUSY`、`-EAGAIN`。
///
/// # Safety
/// `message` 非空时须指向完整、已初始化、对齐且可读的内核消息，调用期间不得改动或释放。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_mq_send(
    source: u64,
    id: u64,
    message: *const abi::oslab_mq_message,
) -> i32 {
    if message.is_null() || source != 0 && !task::is_live(source) {
        return -abi::EINVAL as i32;
    }
    // 队列检查通过后才按调用约定读取请求。消息由整数字段和定长字节数组组成，可复制到内核记录中。
    send(source, id, || Ok(unsafe { message.read() })).map_or_else(|e| -e as i32, |_| 0)
}

/// 按队列调用号 `number` 分派。创建忽略 `id`，其余请求把它当作队列号。
/// `pointer` 在发送时指向用户请求，在接收时指向用户输出区，创建和删除不用。
/// 创建成功返回新队列号，其他操作成功返回 0。失败返回正错误号，没有当前任务时返回 `ENOSYS`。
pub fn dispatch(number: usize, id: u64, pointer: usize) -> Result<usize, i64> {
    // 收发和删除只能用当前任务的身份。创建时也由内核把同一个任务号记为队列所有者。
    let owner = task::current_id().ok_or(abi::ENOSYS)?;
    match number {
        abi::SYS_MQ_CREATE => create(owner).map(|id| id as usize),
        abi::SYS_MQ_DESTROY => destroy(owner, id).map(|_| 0),
        abi::SYS_MQ_SEND => send(owner, id, || user_message(pointer)).map(|_| 0),
        abi::SYS_MQ_RECV => receive(owner, id, pointer).map(|_| 0),
        _ => unreachable!("只在处理四个队列系统调用时进入这里"),
    }
}
