//! 串口一次给出一个字节。先看看是谁在等它，再看交给用户时要写到哪里。

use crate::{abi, runtime::KernelCell, task, user_copy};

/// 串口输入的共享状态。读者可能在等待期间失去前台，待领字节则一直保留到真正读取。
struct Input {
    /// 获准读取的任务号，0 表示暂时没有前台读者。
    owner: u64,
    /// 每次输入易主加一。即使归属经历 A → B → A，代次也能让 A 认出先前的请求已失效。
    generation: u64,
    /// 轮询取到但还没交给用户的一个字节。`None` 表示空，`Some(0)` 是有效数据。
    pending: Option<u8>,
}

/// 内核和时钟中断共享的串口状态，初始无人持有。只在短操作中借用，切换任务前必须归还。
static INPUT: KernelCell<Input> = KernelCell::new(Input {
    owner: 0,
    generation: 0,
    pending: None,
});

/// 将 `id` 与当前读者编号比较，相等返回 `true`。传入 0 可以判断暂时是否没有读者。
pub(crate) fn owns_stdin(id: u64) -> bool {
    // 只取比较结果，结束借用后调用者才能继续操作其他任务或改变归属。
    INPUT.with(|input| input.owner == id)
}

/// 把标准输入交给已经核实的任务 `id`，传 0 撤销指定。换人时唤醒旧读者，使原来的 read 能结束。
/// 没有换人时让它继续等待，两种情况下都保留暂存字节。
pub(crate) fn change_stdin_owner(id: u64) {
    let previous = INPUT.with(|input| {
        let previous = input.owner;
        // 相同编号不用增加代次，否则重复指定同一任务也会使其未完成的 read 失败。
        if previous == id {
            return None;
        }
        input.owner = id;
        input.generation = input.generation.wrapping_add(1);
        Some(previous)
    });
    // 先结束对 INPUT 的借用，再通知调度器。原来没有读者时无需唤醒。
    if let Some(old) = previous.filter(|old| *old != 0) {
        task::wake_input(old);
    }
}

/// 由内核指定读者 `id`，传 0 取消前台资格。成功返回 `Ok(())`。
/// 任务不存在或已退出时返回 `ENOENT`，保留现有读者和代次。
pub fn set_stdin_owner(id: u64) -> Result<(), i64> {
    // 只对非零编号查询任务表，确保新读者仍有机会运行。
    if id != 0 && !task::is_live(id) {
        return Err(abi::ENOENT);
    }
    change_stdin_owner(id);
    Ok(())
}

/// 时钟中断中轮询串口，最多暂存一个字节。成功唤醒等待读取的前台任务才返回 `true`。
/// 没有等待者时不碰串口。写入用户内存的工作留给 `read_stdin`。
pub fn poll_stdin() -> bool {
    if !task::has_input_waiters() {
        return false;
    }
    let reader = INPUT.with(|input| {
        // 上次取出的字节还没交给用户时，不再读串口，以免覆盖暂存内容。
        if input.pending.is_none() {
            input.pending = crate::uart::try_get();
        }
        input.pending.map(|_| input.owner)
    });
    reader.is_some_and(task::wake_input)
}

/// 让前台任务从标准输入 `fd`（0）读一个字节到用户地址 `address`。`count` 表示目的区总字节数。
/// 检查身份后，零长度请求直接返回 `Ok(0)`。其他请求可阻塞，读到一个字节即返回 `Ok(1)`。
/// 描述符不对或失去前台返回 `EBADF`，无当前任务返回 `EPERM`，用户地址错误沿用验证结果。
pub fn read_stdin(fd: usize, address: usize, count: usize) -> Result<usize, i64> {
    if fd != 0 {
        return Err(abi::EBADF);
    }
    let id = task::current_id().ok_or(abi::EPERM)?;
    // 在首次阻塞前一起记下所有者和代次，醒来后才能识别输入是否曾被转交。
    let (owner, generation) = INPUT.with(|input| (input.owner, input.generation));
    if owner != id {
        return Err(abi::EBADF);
    }
    if count == 0 {
        return Ok(0);
    }
    loop {
        // 每次醒来都重查整个目的区。哪怕仅最后一页不可写，也不能先取走按键。
        task::with_current_space(|space| {
            user_copy::validate(space, address, count, user_copy::Direction::WriteToUser)
        })
        .map_err(user_copy::Error::errno)?;
        // 先取走轮询留下的字节。只有没有暂存字节时，or_else 才会尝试从串口读一个。
        let pending = INPUT.with(|input| input.pending.take());
        if let Some(byte) = pending.or_else(crate::uart::try_get) {
            // 验证到复制之间没有切换任务，目的页仍然可写。只把一个字节写到用户缓冲区开头。
            task::with_current_space(|space| {
                user_copy::copy_out(space, address, &[byte]).expect("刚检查过的地址应当可写")
            });
            return Ok(1);
        }

        // 到这里始终关着中断。先登记等待再换栈，期间没有借用 INPUT 或任务表。
        task::block_input();
        // 代次改变就结束旧请求，即使现在又是同一个任务持有前台也不能继续读取。
        if INPUT.with(|input| input.generation) != generation {
            return Err(abi::EBADF);
        }
    }
}

/// 从用户地址 `address` 向串口写出 `count` 个字节，`fd` 只接受标准输出 1 或标准错误 2。
/// 成功返回请求字节数，长度为 0 时不访问缓冲区。描述符错误返回 `EBADF`，地址错误沿用用户复制结果。
pub fn write(fd: usize, address: usize, count: usize) -> Result<usize, i64> {
    if fd != 1 && fd != 2 {
        return Err(abi::EBADF);
    }
    task::with_current_space(|space| {
        // 发往串口的字节无法撤回，必须先检查全部源页。后一页出错时，第一页的内容也不会发出。
        user_copy::validate(space, address, count, user_copy::Direction::ReadFromUser)
            .map_err(user_copy::Error::errno)?;
        let mut bytes = [0; 128];
        let mut done = 0;
        while done < count {
            // 内核只留 128 字节中转空间。最后一批可能更短，只复制和发送尚未处理的部分。
            let n = (count - done).min(bytes.len());
            user_copy::copy_in(space, address + done, &mut bytes[..n])
                .map_err(user_copy::Error::errno)?;
            crate::uart::write(&bytes[..n]);
            done += n;
        }
        Ok(count)
    })
}

/// 任务 `id` 退出时，若仍持有前台，则根据尚存的通知预约交还输入。
/// 没有关联的父任务就撤销读者，后台任务退出不会改变当前归属。
pub fn on_task_exit(id: u64) {
    // 此时退出通知还未投递。先交回前台，父任务收到结果后才能立即读取下一条命令。
    if owns_stdin(id) {
        change_stdin_owner(crate::mq::foreground_parent(id).unwrap_or(0));
    }
}

/// 撤销 `owner` 为 `child` 预约的完成通知后，若孩子仍在前台且父任务仍存活，就把输入交还给父任务。
/// 撤销只影响通知和输入归属，孩子仍可继续运行。
pub fn completion_cancelled(owner: u64, child: u64) {
    // 父任务退出时也会删除自己的队列，不能把前台交还给一个已经退出的任务。
    if owns_stdin(child) && task::is_live(owner) {
        change_stdin_owner(owner);
    }
}
